// #151 fix 2b: CPU sprites through Godot's GPU sprite chain (LiberaFxGodotGpuCpuSprites.h).
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuSort.h"
#include "LiberaFxGodotGpuBatchUploads.h"
#include "Shaders/LiberaGpuRenderGraphBatch.h"
#include "liberafx/LbCpuSpriteGpu.h"
#include "liberafx/LbParticleSort.h"
#include "liberafx/LbProceduralPixel.h"

#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {
// LiberaFxGodotGpuSort.cpp
auto sortTableSize(std::uint32_t capacity) -> std::uint32_t;
auto zeroBuffer(RenderingDevice& device, std::uint32_t words) -> RID;
auto createMethodBuffers(RenderingDevice& device, GpuParticleSortResources& sort, std::uint32_t capacity) -> bool;
auto createSortUniforms(RenderingDevice& device, const GpuParticleSortPipelines& pipelines, const RID& particles,
    const RID& outputs, const RID& order, const GpuParticleSortResources& method,
    std::array<RID, GpuParticleSortPipelines::Count>& uniforms) -> bool;
auto recordSortPasses(RenderingDevice& device, const GpuParticleSortPipelines& pipelines,
    const std::array<RID, GpuParticleSortPipelines::Count>& uniforms, std::uint32_t capacity, std::uint32_t stride,
    std::uint32_t positionOffset, std::uint32_t mode, std::uint32_t size, const float camera[6], std::uint32_t digits,
    std::uint32_t particleBase = 0) -> bool;
} // namespace gpu_runtime_detail

namespace gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;

namespace cpu_sprite_gpu_detail {

constexpr auto kLbParticleBytes = static_cast<std::uint32_t>(kLbCpuSpriteGpuParticleWords * 4);
constexpr auto kLbInstanceBytes = 64u;

// #285 stage 2: after the model-instances kernel, a member whose placement is mirrored (negative determinant) moves to
// the mirrored MultiMesh as kMirror * placement (row 0 negated), and its plain slot is hidden (zero rows); the plain
// members' mirrored slots are hidden. Seen gets 1 when any member moved (read back to show the mirrored instance).
constexpr const char* kLbCpuModelMirrorSource = R"LFX(
#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
layout(set=0,binding=0,std430) buffer PlainBlock { vec4 _Plain[]; };
layout(set=0,binding=1,std430) writeonly buffer MirrorBlock { vec4 _Mirror[]; };
layout(set=0,binding=2,std430) buffer SeenBlock { uint _Seen[]; };
layout(push_constant,std430) uniform Push { uint Count; uint Pad0; uint Pad1; uint Pad2; } pc;
void main()
{
    uint i = gl_GlobalInvocationID.x;
    if (i >= pc.Count) return;
    vec4 r0 = _Plain[i * 4u], r1 = _Plain[i * 4u + 1u], r2 = _Plain[i * 4u + 2u], color = _Plain[i * 4u + 3u];
    float det = r0.x * (r1.y * r2.z - r1.z * r2.y) - r0.y * (r1.x * r2.z - r1.z * r2.x) + r0.z * (r1.x * r2.y - r1.y * r2.x);
    vec4 zero = vec4(0.0);
    if (det < 0.0)
    {
        _Mirror[i * 4u] = -r0; _Mirror[i * 4u + 1u] = r1; _Mirror[i * 4u + 2u] = r2; _Mirror[i * 4u + 3u] = color;
        _Plain[i * 4u] = zero; _Plain[i * 4u + 1u] = zero; _Plain[i * 4u + 2u] = zero;
        atomicOr(_Seen[0], 1u);
    }
    else
    {
        _Mirror[i * 4u] = zero; _Mirror[i * 4u + 1u] = zero; _Mirror[i * 4u + 2u] = zero; _Mirror[i * 4u + 3u] = zero;
    }
}
)LFX";

// The compute pipelines every CPU sprite shares; created and freed on the render thread.
struct Pipelines final {
    RenderingDevice* device = nullptr;
    RID renderShader, renderPipeline, spriteShader, spritePipeline, channelShader, channelPipeline;
    // #265: the batch Render Graph (GpuRenderGraphBatch), compiled the first time a batch draws.
    RID batchShader, batchPipeline;
    // #265: copies a batch's particle values (float4 words) into its values texture (6 texels a value, 256 a row).
    RID valuesShader, valuesPipeline;
    RID modelShader, modelPipeline, mirrorShader, mirrorPipeline; // #285 stage 2, created with the first model
    GpuParticleSortPipelines sort;

    ~Pipelines()
    {
        if (!device) return;
        sort.release(*device);
        for (auto* rid : {&renderPipeline, &renderShader, &spritePipeline, &spriteShader, &channelPipeline, &channelShader,
                 &batchPipeline, &batchShader, &valuesPipeline, &valuesShader,
                 &modelPipeline, &modelShader, &mirrorPipeline, &mirrorShader})
            if (rid->is_valid()) device->free_rid(*rid);
    }

    auto createValues(String& error) -> Result
    {
        if (valuesPipeline.is_valid()) return Result::Ok;
        auto sourceObject = Ref<RDShaderSource>{};
        sourceObject.instantiate();
        sourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, R"(#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer Values { vec4 data[]; } values;
layout(set = 0, binding = 1, rgba32f) uniform restrict writeonly image2D target;
layout(push_constant, std430) uniform Constants { uint texels; uint rowGroups; uint pad0; uint pad1; } constants;
void main() {
    uint texel = gl_GlobalInvocationID.y * constants.rowGroups * 64u + gl_GlobalInvocationID.x;
    if (texel >= constants.texels) return;
    imageStore(target, ivec2(int(texel % 1536u), int(texel / 1536u)), values.data[texel]);
}
)");
        const auto spirv = liberafx::godot_adapter::cachedSpirv(*device, sourceObject);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, "Godot could not compile the CPU sprite batch values copy", Result::NotReady);
        valuesShader = device->shader_create_from_spirv(spirv, "LiberaFX CPU sprite batch values");
        valuesPipeline = valuesShader.is_valid() ? device->compute_pipeline_create(valuesShader) : RID{};
        return valuesPipeline.is_valid() ? Result::Ok : fail(error, "Godot could not create the CPU sprite batch values copy", Result::NotReady);
    }

    auto createBatch(String& error) -> Result
    {
        if (batchPipeline.is_valid()) return Result::Ok;
        auto sourceObject = Ref<RDShaderSource>{};
        sourceObject.instantiate();
        sourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbGpuRenderGraphBatch);
        const auto spirv = liberafx::godot_adapter::cachedSpirv(*device, sourceObject);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, "Godot could not compile the CPU sprite batch Render Graph", Result::NotReady);
        batchShader = device->shader_create_from_spirv(spirv, "LiberaFX CPU sprite batch Render Graph");
        batchPipeline = batchShader.is_valid() ? device->compute_pipeline_create(batchShader) : RID{};
        return batchPipeline.is_valid() ? Result::Ok : fail(error, "Godot could not create the CPU sprite batch Render Graph", Result::NotReady);
    }

    auto compute(const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
    {
        auto sourceObject = Ref<RDShaderSource>{};
        sourceObject.instantiate();
        sourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, source);
        const auto spirv = liberafx::godot_adapter::cachedSpirv(*device, sourceObject);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, String("Godot could not compile the CPU sprite ") + name, Result::NotReady);
        shader = device->shader_create_from_spirv(spirv, String("LiberaFX CPU sprite ") + name);
        pipeline = shader.is_valid() ? device->compute_pipeline_create(shader) : RID{};
        return pipeline.is_valid() ? Result::Ok : fail(error, String("Godot could not create the CPU sprite ") + name, Result::NotReady);
    }

    auto create(String& error) -> Result
    {
        auto result = compute(kLbRenderGraphSource, "Render Graph", renderShader, renderPipeline, error);
        if (result == Result::Ok) result = compute(kLbSpriteInstancesSource, "instance shader", spriteShader, spritePipeline, error);
        if (result == Result::Ok) result = compute(kLbSpriteChannelsSource, "channel shader", channelShader, channelPipeline, error);
        return result;
    }

    // #285 stage 2: the model-instances kernel and the mirror pass, the first time a model takes the chain.
    auto createModel(String& error) -> Result
    {
        if (modelPipeline.is_valid() && mirrorPipeline.is_valid()) return Result::Ok;
        auto result = compute(kLbModelInstancesSource, "model instance shader", modelShader, modelPipeline, error);
        if (result == Result::Ok) result = compute(kLbCpuModelMirrorSource, "model mirror shader", mirrorShader, mirrorPipeline, error);
        return result;
    }
};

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

void freeRid(RenderingDevice& device, RID& rid, bool uniformSet = false)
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

struct CpuSpriteGpu::State final {
    CpuSpriteGpuConfig config;
    // Render thread only.
    std::shared_ptr<Pipelines> pipelines;
    RenderingDevice* device = nullptr;
    std::uint32_t capacity = 0; // particles the buffers hold
    RID particles, custom, packet, registers, outputs, renderParameters, renderUniforms;
    RID timeline, spriteCustom, channels, spriteParameters, spriteUniforms, channelUniforms, boundBuffer;
    // #285 stage 2, models: the model-instances parameters and bindings, the mirror pass's bindings and its seen word.
    RID modelParameters, modelUniforms, mirrorUniforms, mirrorSeen, boundMirror;
    std::atomic<bool> mirrorPending{false}, mirrorRead{false}, mirrored{false};
    GpuParticleSortResources sort;
    // #265 batch frames: the members' segments and each particle's member, grown by powers of two (members: segments).
    RID segments, segmentOf, batchUniforms;
    std::uint32_t segmentCapacity = 0;
    PackedByteArray segmentOfBytes; // render thread scratch
    Uploads particleUploads, customUploads, valueUploads; // render thread
    // #265 Procedural Material batches: the members' values (valuesCapacity values) and the texture they are copied to.
    RID valuesBuffer, valuesImage, valuesUniforms;
    std::uint32_t valuesCapacity = 0;
    // Main thread: the textures the material reads.
    Ref<Texture2DRD> channelTexture, slotTexture, valuesTexture;
    // Auto bounds (cpu-particle-speed.md, "Bounds"): the downloads in flight, each with the CPU position box of the
    // frame it drew, and how far the drawn sprites reached past it (written by the download callback).
    mutable std::mutex lock;
    std::array<bool, 2> pending{};
    std::array<liberafx::CpuSpriteGpuBox, 2> pendingPositions{};
    liberafx::CpuSpriteGpuReachTracker reach;

    auto parts() const -> std::uint32_t { return std::max(1u, config.parts); }
    auto sorted() const -> bool { return config.sortMode > 0 && config.sortMode < 5; }

    void releaseSized()
    {
        if (!device) return;
        for (auto* set : {&renderUniforms, &spriteUniforms, &channelUniforms, &batchUniforms, &modelUniforms, &mirrorUniforms})
            freeRid(*device, *set, true);
        freeRid(*device, segmentOf);
        boundBuffer = RID{};
        boundMirror = RID{};
        for (auto& set : sort.uniforms) freeRid(*device, set, true);
        for (auto* rid : {&particles, &custom, &registers, &outputs, &spriteCustom, &channels, &sort.order, &sort.drawnSlots,
                 &sort.slotImage, &sort.plan, &sort.digits, &sort.counts})
            freeRid(*device, *rid);
        capacity = 0;
    }

    void releaseAll()
    {
        releaseSized();
        if (device)
        {
            for (auto* rid : {&packet, &renderParameters, &timeline, &spriteParameters, &segments, &modelParameters, &mirrorSeen})
                freeRid(*device, *rid);
            releaseValues();
        }
        segmentCapacity = 0;
        pipelines.reset();
    }

    void releaseValues()
    {
        if (!device) return;
        freeRid(*device, valuesUniforms, true);
        freeRid(*device, valuesImage);
        freeRid(*device, valuesBuffer);
        valuesCapacity = 0;
    }

    // #265 render thread: room for wanted particle values (powers of two) and the copy's bindings.
    auto growValues(std::uint32_t wanted, String& error) -> Result
    {
        if (!device || !pipelines) return fail(error, "The CPU sprite chain is not ready", Result::NotReady);
        if (const auto created = pipelines->createValues(error); created != Result::Ok) return created;
        releaseValues();
        auto size = 256u;
        while (size < wanted) size <<= 1;
        const auto rows = (size + 255u) / 256u;
        if (rows > std::uint64_t(device->limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
            return fail(error, "CPU sprite values exceed this device's texture limits", Result::InsufficientWork);
        valuesBuffer = storage(*device, std::uint64_t{size} * sizeof(LiberaParticleMaterialValues));
        valuesImage = texture(*device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, 1536u, rows);
        if (!valuesBuffer.is_valid() || !valuesImage.is_valid())
            return fail(error, "Could not allocate the CPU sprite batch values", Result::InsufficientWork);
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, valuesBuffer));
        bindings.append(imageUniform(1, valuesImage));
        valuesUniforms = device->uniform_set_create(bindings, pipelines->valuesShader, 0);
        if (!valuesUniforms.is_valid()) return fail(error, "Could not bind the CPU sprite batch values", Result::InsufficientWork);
        valuesCapacity = size;
        return Result::Ok;
    }

    // #265 render thread: every member's values at its offset (part-major over the batch), then into the texture.
    void recordValues(const CpuSpriteGpuFrame& frame)
    {
        constexpr auto value = std::uint32_t{sizeof(LiberaParticleMaterialValues)};
        const auto parts = frame.valueParts, total = frame.count;
        if (!valuesUniforms.is_valid() || std::uint64_t{total} * parts > valuesCapacity) return;
        auto first = 0u;
        valueUploads.begin(*device, valuesBuffer);
        const auto upload = [&](const CpuSpriteGpuFrame& member) {
            const auto count = member.count;
            if (count != 0 && static_cast<std::uint64_t>(member.values.size()) >= std::uint64_t{count} * parts * value)
            {
                if (parts == 1) valueUploads.add(first * value, count * value, member.values);
                else
                    for (auto part = 0u; part < parts; ++part) // a slice per part (the uncommon multi-part card)
                        device->buffer_update(valuesBuffer, (part * total + first) * value, count * value,
                            member.values.slice(std::int64_t{part} * count * value, std::int64_t{part + 1} * count * value));
            }
            first += count;
        };
        if (frame.members.empty()) upload(frame); // a batch of one draws its member's frame
        for (const auto& member : frame.members) upload(*member);
        valueUploads.end();
        const auto texels = total * parts * (value / 16u);
        const auto groups = (texels + 63u) / 64u;
        const auto rowGroups = std::min(groups, 65535u);
        auto push = PackedByteArray{};
        push.resize(16);
        push.fill(0);
        putWord(push.ptrw(), texels);
        putWord(push.ptrw() + 4, rowGroups);
        auto list = device->compute_list_begin();
        if (list < 0) return;
        device->compute_list_bind_compute_pipeline(list, pipelines->valuesPipeline);
        device->compute_list_bind_uniform_set(list, valuesUniforms, 0);
        device->compute_list_set_push_constant(list, push, 16);
        device->compute_list_dispatch(list, rowGroups, (groups + rowGroups - 1) / rowGroups, 1);
        device->compute_list_end();
    }

    // Render thread: buffers for capacity particles.
    auto grow(std::uint32_t wanted, String& error) -> Result
    {
        if (!device)
        {
            auto* server = RenderingServer::get_singleton();
            device = server ? server->get_rendering_device() : nullptr;
            if (!device) return fail(error, "CPU sprites on the GPU need the global RenderingDevice", Result::NotReady);
        }
        if (!pipelines)
        {
            pipelines = sharedPipelines().lock();
            if (!pipelines)
            {
                pipelines = std::make_shared<Pipelines>();
                pipelines->device = device;
                if (const auto created = pipelines->create(error); created != Result::Ok)
                {
                    pipelines.reset();
                    return created;
                }
                sharedPipelines() = pipelines;
            }
        }
        if (config.model)
            if (const auto created = pipelines->createModel(error); created != Result::Ok) return created;
        if (sorted() && !pipelines->sort.ready())
            if (const auto created = pipelines->sort.create(*device, error); created != Result::Ok) return created;
        const auto& program = *config.program->program;
        if (!packet.is_valid())
        {
            auto bytes = PackedByteArray{};
            bytes.resize(static_cast<std::int64_t>(program.packet.size()));
            std::memcpy(bytes.ptrw(), program.packet.data(), program.packet.size());
            packet = device->storage_buffer_create(static_cast<std::uint32_t>(bytes.size()), bytes);
            renderParameters = device->uniform_buffer_create(kLbRenderParameterBytes);
            spriteParameters = device->uniform_buffer_create(kLbSpriteParameterBytes);
            auto records = PackedByteArray{};
            records.resize(static_cast<std::int64_t>(std::max<std::size_t>(4, (config.timeline.size() + 3) / 4 * 4) * 4));
            records.fill(0);
            if (!config.timeline.empty()) std::memcpy(records.ptrw(), config.timeline.data(), config.timeline.size() * 4);
            timeline = device->storage_buffer_create(static_cast<std::uint32_t>(records.size()), records);
            if (config.model)
            {
                modelParameters = device->uniform_buffer_create(kLbModelParameterBytes);
                mirrorSeen = storage(*device, 16);
            }
            if (!packet.is_valid() || !renderParameters.is_valid() || !spriteParameters.is_valid() || !timeline.is_valid() ||
                (config.model && (!modelParameters.is_valid() || !mirrorSeen.is_valid())))
                return fail(error, "Could not allocate the CPU sprite GPU program", Result::InsufficientWork);
        }
        releaseSized();
        auto size = 64u;
        while (size < wanted) size <<= 1;
        const auto instances = size * parts();
        const auto rows = sprites::channelRows(instances);
        if (rows > std::uint64_t(device->limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
            return fail(error, "CPU sprite instances exceed this device's texture limits", Result::InsufficientWork);
        particles = storage(*device, std::uint64_t{size} * kLbParticleBytes);
        segmentOf = storage(*device, std::uint64_t{size} * 4);
        custom = storage(*device, std::uint64_t{size} * config.program->customStride * 4);
        registers = storage(*device, std::uint64_t{size} * std::max(1u, program.registers) * 4); // #225: register words
        outputs = storage(*device, std::uint64_t{size} * std::max(1u, program.stride) * 4);
        spriteCustom = storage(*device, std::uint64_t{instances} * kLbInstanceBytes);
        channels = texture(*device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, sprites::kLbInstancesPerRow * 4u, rows);
        sort.size = sorted() ? sortTableSize(size) : 0u;
        sort.digitCount = sorted() && config.sortBox ? particleSortDigits({static_cast<ParticleSortMode>(config.sortMode),
            static_cast<ParticleSortMethod>(config.sortMethod), config.sortResolution}) : 0u;
        sort.order = zeroBuffer(*device, std::max(1u, sort.size) * 2);
        sort.drawnSlots = storage(*device, std::uint64_t{instances} * 4);
        sort.slotImage = texture(*device, RenderingDevice::DATA_FORMAT_R32_SFLOAT, sprites::kLbInstancesPerRow, rows);
        if (!particles.is_valid() || !custom.is_valid() || !registers.is_valid() || !outputs.is_valid() ||
            !spriteCustom.is_valid() || !channels.is_valid() || !sort.order.is_valid() || !sort.drawnSlots.is_valid() ||
            !sort.slotImage.is_valid() || !segmentOf.is_valid() || !createMethodBuffers(*device, sort, size))
            return fail(error, "Could not allocate the CPU sprite GPU buffers", Result::InsufficientWork);
        // gpu-render-graph@4: 0 Particles, 1 CustomData, 2 Instructions, 3 Registers, 4 Outputs, 5 Parameters.
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, particles));
        bindings.append(storageUniform(1, custom));
        bindings.append(storageUniform(2, packet));
        bindings.append(storageUniform(3, registers));
        bindings.append(storageUniform(4, outputs));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(5);
        parameters->add_id(renderParameters);
        bindings.append(parameters);
        renderUniforms = device->uniform_set_create(bindings, pipelines->renderShader, 0);
        auto channelBindings = TypedArray<RDUniform>{};
        channelBindings.append(storageUniform(0, spriteCustom));
        channelBindings.append(imageUniform(1, channels));
        channelBindings.append(storageUniform(2, sort.drawnSlots));
        channelBindings.append(imageUniform(3, sort.slotImage));
        channelUniforms = device->uniform_set_create(channelBindings, pipelines->channelShader, 0);
        if (!renderUniforms.is_valid() || !channelUniforms.is_valid())
            return fail(error, "Could not bind the CPU sprite GPU buffers", Result::NotReady);
        capacity = size;
        return Result::Ok;
    }

    // Render thread: the sprite-instances bindings, for the MultiMesh's current buffer.
    auto bindInstances(const RID& buffer) -> bool
    {
        if (buffer == boundBuffer && spriteUniforms.is_valid() && device->uniform_set_is_valid(spriteUniforms)) return true;
        freeRid(*device, spriteUniforms, true);
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, particles));
        bindings.append(storageUniform(1, outputs));
        bindings.append(storageUniform(2, timeline));
        bindings.append(storageUniform(3, buffer));
        bindings.append(storageUniform(4, spriteCustom));
        bindings.append(storageUniform(5, sort.order));
        bindings.append(storageUniform(6, sort.drawnSlots));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(7);
        parameters->add_id(spriteParameters);
        bindings.append(parameters);
        spriteUniforms = device->uniform_set_create(bindings, pipelines->spriteShader, 0);
        boundBuffer = spriteUniforms.is_valid() ? buffer : RID{};
        return spriteUniforms.is_valid();
    }

    // #265 render thread: room for members segments and the batch Render Graph's bindings.
    auto bindBatch(std::uint32_t members) -> bool
    {
        String error;
        if (pipelines->createBatch(error) != Result::Ok) return false;
        if (members > segmentCapacity || !segments.is_valid())
        {
            freeRid(*device, batchUniforms, true);
            freeRid(*device, segments);
            auto size = 16u;
            while (size < members) size <<= 1;
            segments = storage(*device, std::uint64_t{size} * kLbSegmentVectors * 16);
            if (!segments.is_valid()) return false;
            segmentCapacity = size;
        }
        if (batchUniforms.is_valid() && device->uniform_set_is_valid(batchUniforms)) return true;
        // gpu-render-graph-batch@1: 0 Particles, 1 CustomData, 2 Instructions, 3 Registers, 4 Outputs, 5 Segments,
        // 6 SegmentOf; the constants are push constants.
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, particles));
        bindings.append(storageUniform(1, custom));
        bindings.append(storageUniform(2, packet));
        bindings.append(storageUniform(3, registers));
        bindings.append(storageUniform(4, outputs));
        bindings.append(storageUniform(5, segments));
        bindings.append(storageUniform(6, segmentOf));
        batchUniforms = device->uniform_set_create(bindings, pipelines->batchShader, 0);
        return batchUniforms.is_valid();
    }

    // #285 stage 2, render thread: the model-instances and mirror bindings, for the MultiMeshes' current buffers.
    auto bindModel(const RID& buffer, const RID& mirror) -> bool
    {
        if (buffer == boundBuffer && mirror == boundMirror && modelUniforms.is_valid() && mirrorUniforms.is_valid() &&
            device->uniform_set_is_valid(modelUniforms) && device->uniform_set_is_valid(mirrorUniforms))
            return true;
        freeRid(*device, modelUniforms, true);
        freeRid(*device, mirrorUniforms, true);
        // gpu-model-instances: 0 Particles, 1 Outputs, 2 Instances, 3 Order, 4 Parameters.
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, particles));
        bindings.append(storageUniform(1, outputs));
        bindings.append(storageUniform(2, buffer));
        bindings.append(storageUniform(3, sort.order));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(4);
        parameters->add_id(modelParameters);
        bindings.append(parameters);
        modelUniforms = device->uniform_set_create(bindings, pipelines->modelShader, 0);
        auto mirrorBindings = TypedArray<RDUniform>{};
        mirrorBindings.append(storageUniform(0, buffer));
        mirrorBindings.append(storageUniform(1, mirror));
        mirrorBindings.append(storageUniform(2, mirrorSeen));
        mirrorUniforms = device->uniform_set_create(mirrorBindings, pipelines->mirrorShader, 0);
        const auto bound = modelUniforms.is_valid() && mirrorUniforms.is_valid();
        boundBuffer = bound ? buffer : RID{};
        boundMirror = bound ? mirror : RID{};
        return bound;
    }

    // Render thread: the frame's Render Graph, sort, instances and channels.
    void record(const RID& multiMesh, const RID& mirrorMultiMesh, const CpuSpriteGpuFrame& frame,
        const std::shared_ptr<State>& self);
    void recordModel(const RID& buffer, const RID& mirror, const CpuSpriteGpuFrame& frame, bool sortedFrame,
        const std::shared_ptr<State>& self);
    void measure(const RID& buffer, std::uint32_t instances, const liberafx::CpuSpriteGpuBox& positions,
        const std::shared_ptr<State>& self);
};

namespace cpu_sprite_gpu_detail {

// How far the downloaded instances (rows 0-2 of each Transform3D: axes and origin, in the instance's space) reach past
// the CPU position box of the frame they drew.
class BoundsCallable final : public CallableCustom {
public:
    BoundsCallable(const std::shared_ptr<CpuSpriteGpu::State>& state, std::uint32_t slot) : state_(state), slot_(slot) {}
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
        auto positions = liberafx::CpuSpriteGpuBox{};
        {
            std::lock_guard<std::mutex> guard(state->lock);
            positions = state->pendingPositions[slot_];
        }
        auto reach = -1.0;
        if (count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY)
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            // As the CPU path measures: a sprite's quad spans +-0.5 along its X and Y columns, a model its mesh box.
            reach = liberafx::cpuSpriteGpuReach(reinterpret_cast<const float*>(bytes.ptr()),
                static_cast<std::size_t>(bytes.size()) / kLbInstanceBytes, state->config.meshCentre.data(),
                state->config.meshExtent.data(), positions);
        }
        std::lock_guard<std::mutex> guard(state->lock);
        state->pending[slot_] = false;
        state->reach.add(reach);
    }

private:
    std::weak_ptr<CpuSpriteGpu::State> state_;
    std::uint32_t slot_;
};

} // namespace cpu_sprite_gpu_detail

void CpuSpriteGpu::State::measure(const RID& buffer, std::uint32_t instances, const liberafx::CpuSpriteGpuBox& positions,
    const std::shared_ptr<State>& self)
{
    auto slot = -1;
    {
        std::lock_guard<std::mutex> guard(lock);
        for (auto index = 0u; index < pending.size() && slot < 0; ++index)
            if (!pending[index])
            {
                pending[index] = true;
                pendingPositions[index] = positions;
                slot = static_cast<int>(index);
            }
    }
    if (slot < 0) return; // every download in flight: skip, never wait
    if (device->buffer_get_data_async(buffer, Callable(memnew(BoundsCallable(self, static_cast<std::uint32_t>(slot)))), 0,
            instances * kLbInstanceBytes) != OK)
    {
        std::lock_guard<std::mutex> guard(lock);
        pending[slot] = false;
    }
}

void CpuSpriteGpu::State::record(const RID& multiMesh, const RID& mirrorMultiMesh, const CpuSpriteGpuFrame& frame,
    const std::shared_ptr<State>& self)
{
    auto* server = RenderingServer::get_singleton();
    if (!device || !server || capacity < frame.count || frame.count == 0) return;
    const auto& program = *config.program->program;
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
        particleUploads.begin(*device, particles);
        customUploads.begin(*device, custom);
        for (auto index = 0u; index < members; ++index)
        {
            const auto& member = *frame.members[index];
            if (first + member.count > count) break;
            particleUploads.add(first * kLbParticleBytes, member.count * kLbParticleBytes, member.particles);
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
        // Push constants (std430): Capacity, OutputStride, Time, pad, ViewProjection, PositionSlot, padded to 48 bytes.
        auto push = PackedByteArray{};
        push.resize(48);
        push.fill(0);
        auto* bytes = push.ptrw();
        putWord(bytes, count);
        putWord(bytes + 4, program.stride);
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 16 + lane * 4, frame.projection[lane]);
        putWord(bytes + 32, static_cast<std::uint32_t>(std::max(program.slots[0], 0)));
        auto list = device->compute_list_begin();
        if (list < 0) return;
        device->compute_list_bind_compute_pipeline(list, pipelines->batchPipeline);
        device->compute_list_bind_uniform_set(list, batchUniforms, 0);
        device->compute_list_set_push_constant(list, push, 36); // the declared block's size (std430, no tail padding)
        device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
        device->compute_list_end();
    }
    else
    {
        device->buffer_update(particles, 0, static_cast<std::uint32_t>(frame.particles.size()), frame.particles);
        if (!frame.custom.is_empty()) device->buffer_update(custom, 0, static_cast<std::uint32_t>(frame.custom.size()), frame.custom);
        if (frame.valueParts != 0) recordValues(frame); // #265 a batch of one
        // The Render Graph (gpu-render-graph Parameters): the CPU evaluator's view, draw context, size scale and tier; its
        // Time reads 0 as on the CPU.
        auto parameters = PackedByteArray{};
        parameters.resize(kLbRenderParameterBytes);
        parameters.fill(0);
        auto* data = parameters.ptrw();
        putWord(data, count);
        putWord(data + 4, program.stride);
        putFloat(data + 12, frame.sizeScale);
        for (auto index = 0u; index < frame.renderRows.size(); ++index) putFloat(data + 16 + index * 4, frame.renderRows[index]);
        putWord(data + 144, frame.qualityTier);
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(data + 160 + lane * 4, frame.projection[lane]);
        // #249: LodFade stored as 1 - fade, 1 - progress, direction, 0 (zero = fully shown).
        putFloat(data + kLbRenderLodFadeOffset, 1.0f - frame.lodFade[0]);
        putFloat(data + kLbRenderLodFadeOffset + 4, 1.0f - frame.lodFade[1]);
        putFloat(data + kLbRenderLodFadeOffset + 8, frame.lodFade[2]);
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
            static_cast<std::uint32_t>(std::max(program.slots[0], 0)), config.sortMode, sortTableSize(count), camera, digits);
    }
    if (config.model)
    {
        recordModel(buffer, mirror, frame, sortedFrame, self);
        return;
    }
    // gpu-sprite-instances Parameters: Capacity, OutputStride, Slots (position, right, up), MoreSlots (size, color, the
    // CPU flag), SpriteInfo (parts, frame blending, has a timeline, sorted), Rows 0-2 (effect world to the instance's
    // space) and 3-5 (identity).
    auto sprite = PackedByteArray{};
    sprite.resize(kLbSpriteParameterBytes);
    sprite.fill(0);
    auto* data = sprite.ptrw();
    putWord(data, count);
    putWord(data + 4, program.stride);
    for (auto slot = 0u; slot < 3; ++slot) putWord(data + 16 + slot * 4, static_cast<std::uint32_t>(std::max(program.slots[slot], 0)));
    putWord(data + 32, static_cast<std::uint32_t>(std::max(program.slots[3], 0)));
    putWord(data + 36, static_cast<std::uint32_t>(std::max(program.slots[4], 0)));
    putWord(data + 40, 1u);
    putWord(data + 48, parts());
    putWord(data + 52, config.frameBlend ? 1u : 0u);
    putWord(data + 56, config.timeline.empty() ? 0u : 1u);
    putWord(data + 60, sortedFrame ? 1u : 0u);
    for (auto index = 0u; index < 12; ++index) putFloat(data + 64 + index * 4, frame.instanceRows[index]);
    for (auto row = 0u; row < 3; ++row) putFloat(data + 112 + (row * 4 + row) * 4, 1.0f);
    device->buffer_update(spriteParameters, 0, kLbSpriteParameterBytes, sprite);
    auto push = PackedByteArray{};
    push.resize(16);
    push.fill(0);
    putWord(push.ptrw(), instances);
    auto list = device->compute_list_begin();
    if (list < 0) return;
    device->compute_list_bind_compute_pipeline(list, pipelines->spritePipeline);
    device->compute_list_bind_uniform_set(list, spriteUniforms, 0);
    device->compute_list_dispatch(list, (instances + 63) / 64, 1, 1);
    device->compute_list_add_barrier(list);
    device->compute_list_bind_compute_pipeline(list, pipelines->channelPipeline);
    device->compute_list_bind_uniform_set(list, channelUniforms, 0);
    device->compute_list_set_push_constant(list, push, 16);
    device->compute_list_dispatch(list, (instances * 4 + 63) / 64, 1, 1);
    device->compute_list_end();
    if (frame.positions.valid) measure(buffer, instances, frame.positions, self);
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
    const auto count = frame.count;
    auto parameters = PackedByteArray{};
    parameters.resize(kLbModelParameterBytes);
    parameters.fill(0);
    auto* data = parameters.ptrw();
    const auto slot = [&](std::size_t index) { return static_cast<std::uint32_t>(std::max(program.slots[index], 0)); };
    putWord(data, count);
    putWord(data + 4, program.stride);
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
    const auto list = device->compute_list_begin();
    if (list < 0) return;
    device->compute_list_bind_compute_pipeline(list, pipelines->modelPipeline);
    device->compute_list_bind_uniform_set(list, modelUniforms, 0);
    device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
    device->compute_list_add_barrier(list);
    device->compute_list_bind_compute_pipeline(list, pipelines->mirrorPipeline);
    device->compute_list_bind_uniform_set(list, mirrorUniforms, 0);
    device->compute_list_set_push_constant(list, push, 16);
    device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
    device->compute_list_end();
    if (!mirrorPending.exchange(true) &&
        device->buffer_get_data_async(mirrorSeen, Callable(memnew(cpu_sprite_gpu_detail::MirrorCallable(self))), 0, 16) != OK)
        mirrorPending = false;
    if (frame.positions.valid) measure(buffer, count, frame.positions, self);
}

namespace {
// Main thread: runs task on the render thread and waits for it.
auto runAndWait(std::function<Result()> task, String& error) -> Result
{
    auto result = Result::NotReady;
    if (!enqueue([&result, &task]() { result = task(); }))
        return fail(error, "Godot RenderingServer is unavailable", Result::NotReady);
    if (auto* server = RenderingServer::get_singleton()) server->force_sync();
    return result;
}
} // namespace

CpuSpriteGpu::CpuSpriteGpu(CpuSpriteGpuConfig config) : state_(std::make_shared<State>())
{
    state_->config = std::move(config);
    state_->channelTexture.instantiate();
    state_->slotTexture.instantiate();
    state_->valuesTexture.instantiate();
}

CpuSpriteGpu::~CpuSpriteGpu()
{
    if (!state_) return;
    state_->channelTexture->set_texture_rd_rid(RID{});
    state_->slotTexture->set_texture_rd_rid(RID{});
    state_->valuesTexture->set_texture_rd_rid(RID{});
    auto state = state_;
    // Frees after every queued frame; a download still in flight finds the state gone and drops its rows.
    enqueue([state]() mutable {
        state->releaseAll();
        state.reset();
    });
}

auto CpuSpriteGpu::reserve(std::uint32_t count, String& error) -> Result
{
    if (!state_->config.program || !state_->config.program->program) return fail(error, "No CPU sprite GPU program", Result::InvalidBinary);
    if (count <= state_->capacity && state_->capacity != 0) return Result::Ok;
    // The material's textures let go of the old images first (Texture2DRD updates on the render thread, in order).
    state_->channelTexture->set_texture_rd_rid(RID{});
    state_->slotTexture->set_texture_rd_rid(RID{});
    auto& state = *state_;
    const auto result = runAndWait([&state, count, &error]() { return state.grow(count, error); }, error);
    if (result != Result::Ok) return result;
    state_->channelTexture->set_texture_rd_rid(state_->channels);
    state_->slotTexture->set_texture_rd_rid(state_->sort.slotImage);
    return Result::Ok;
}

void CpuSpriteGpu::submit(const RID& multiMesh, std::shared_ptr<const CpuSpriteGpuFrame> frame, const RID& mirrorMultiMesh)
{
    if (!frame || frame->count == 0) return;
    auto state = state_;
    enqueue([state, multiMesh, mirrorMultiMesh, frame]() { state->record(multiMesh, mirrorMultiMesh, *frame, state); });
}

auto CpuSpriteGpu::mirrored() const -> bool
{
    return !state_->mirrorRead || state_->mirrored;
}

auto CpuSpriteGpu::parts() const -> std::uint32_t
{
    return state_->parts();
}

auto CpuSpriteGpu::config() const -> const CpuSpriteGpuConfig&
{
    return state_->config;
}

auto CpuSpriteGpu::chainHash() const -> std::uint64_t
{
    if (chainHash_ != 0) return chainHash_;
    const auto& config = state_->config;
    auto hash = std::uint64_t{1469598103934665603ull};
    const auto mix = [&hash](const void* data, std::size_t bytes) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (auto index = std::size_t{}; index < bytes; ++index) hash = (hash ^ p[index]) * 1099511628211ull;
    };
    if (config.program && config.program->program)
    {
        const auto& program = *config.program->program;
        mix(program.packet.data(), program.packet.size());
        mix(&program.stride, sizeof program.stride);
        mix(&program.registers, sizeof program.registers);
        mix(program.slots.data(), sizeof(program.slots[0]) * program.slots.size());
        mix(&config.program->customStride, sizeof config.program->customStride);
    }
    mix(&config.parts, sizeof config.parts);
    if (!config.timeline.empty()) mix(config.timeline.data(), config.timeline.size() * sizeof(float));
    const std::uint32_t flags[]{config.frameBlend ? 1u : 0u, config.sortMode, config.sortMethod, config.sortResolution,
        config.sortBox ? 1u : 0u};
    mix(flags, sizeof flags);
    if (config.sortBox)
    {
        mix(config.sortCenter.data(), sizeof config.sortCenter);
        mix(config.sortExtent.data(), sizeof config.sortExtent);
    }
    chainHash_ = hash == 0 ? 1 : hash;
    return chainHash_;
}

void appendSegment(const CpuSpriteGpuFrame& frame, const std::array<double, 3>& offset, std::vector<float>& segments)
{
    segments.insert(segments.end(), frame.renderRows.begin(), frame.renderRows.end()); // view rows, then draw rows
    segments.push_back(static_cast<float>(offset[0]));
    segments.push_back(static_cast<float>(offset[1]));
    segments.push_back(static_cast<float>(offset[2]));
    segments.push_back(frame.sizeScale);
    // #249: as the gpu-render-graph LodFade constant stores it (1 - fade, 1 - progress, direction, 0).
    segments.push_back(1.0f - frame.lodFade[0]);
    segments.push_back(1.0f - frame.lodFade[1]);
    segments.push_back(frame.lodFade[2]);
    segments.push_back(0.0f);
    auto tier = 0.0f;
    std::memcpy(&tier, &frame.qualityTier, sizeof tier);
    segments.push_back(tier);
    segments.push_back(0.0f);
    segments.push_back(0.0f);
    segments.push_back(0.0f);
}

auto CpuSpriteGpu::sorted() const -> bool
{
    return state_->sorted();
}

auto CpuSpriteGpu::channelTexture() const -> Ref<Texture2DRD>
{
    return state_->channelTexture;
}

auto CpuSpriteGpu::reserveValues(std::uint32_t count, String& error) -> Result
{
    if (count <= state_->valuesCapacity && state_->valuesCapacity != 0) return Result::Ok;
    if (state_->capacity == 0) return fail(error, "The CPU sprite chain has no buffers yet", Result::NotReady);
    state_->valuesTexture->set_texture_rd_rid(RID{});
    auto& state = *state_;
    const auto result = runAndWait([&state, count, &error]() { return state.growValues(count, error); }, error);
    if (result != Result::Ok) return result;
    state_->valuesTexture->set_texture_rd_rid(state_->valuesImage);
    return Result::Ok;
}

auto CpuSpriteGpu::valuesTexture() const -> Ref<Texture2DRD>
{
    return state_->valuesTexture;
}

void CpuSpriteGpu::releaseFrameValues()
{
    for (auto& frame : frames_)
        if (frame && frame.use_count() == 1 && !frame->values.is_empty()) frame->values = PackedByteArray{};
}

auto CpuSpriteGpu::slotTexture() const -> Ref<Texture2DRD>
{
    return state_->slotTexture;
}

auto CpuSpriteGpu::instanceChannels() const -> RID
{
    return state_->spriteCustom;
}

auto CpuSpriteGpu::takeFrame() -> std::shared_ptr<CpuSpriteGpuFrame>
{
    for (auto& frame : frames_)
    {
        if (!frame || frame.use_count() != 1) continue;
        // Reset like a new frame, keeping the arrays' storage (resized by the caller, mostly to the same size).
        auto particles = std::move(frame->particles);
        auto custom = std::move(frame->custom);
        *frame = CpuSpriteGpuFrame{};
        frame->particles = std::move(particles);
        frame->custom = std::move(custom);
        return frame;
    }
    auto made = std::make_shared<CpuSpriteGpuFrame>();
    for (auto& frame : frames_)
        if (!frame || frame.use_count() != 1) { if (!frame) { frame = made; break; } }
    return made;
}

auto CpuSpriteGpu::reachMargin(double estimate, double& out) const -> bool
{
    std::lock_guard<std::mutex> guard(state_->lock);
    state_->reach.estimate(estimate);
    if (!state_->reach.known()) return false;
    out = state_->reach.margin();
    return true;
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto CpuSpriteGpu::readInstances(const RID& multiMesh, std::uint32_t count, std::vector<float>& instances,
    std::vector<float>& channels) -> bool
{
    instances.clear();
    channels.clear();
    auto& state = *state_;
    auto error = String{};
    const auto total = count * state.parts();
    const auto result = runAndWait([&]() -> Result {
        auto* server = RenderingServer::get_singleton();
        if (!state.device || !server || total == 0) return Result::NotReady;
        const auto buffer = server->multimesh_get_buffer_rd_rid(multiMesh);
        const auto bytes = state.device->buffer_get_data(buffer, 0, total * kLbInstanceBytes);
        const auto image = state.device->texture_get_data(state.channels, 0);
        if (bytes.size() != static_cast<std::int64_t>(total) * kLbInstanceBytes) return Result::NotReady;
        instances.resize(std::size_t{total} * 16);
        std::memcpy(instances.data(), bytes.ptr(), instances.size() * 4);
        const auto* texels = reinterpret_cast<const float*>(image.ptr());
        channels.resize(std::size_t{total} * 16);
        for (auto instance = 0u; instance < total; ++instance)
        {
            const auto row = instance / sprites::kLbInstancesPerRow, column = instance % sprites::kLbInstancesPerRow;
            const auto offset = (std::size_t{row} * sprites::kLbInstancesPerRow * 4 + column * 4) * 4;
            if ((offset + 16) * 4 > static_cast<std::size_t>(image.size())) return Result::NotReady;
            std::memcpy(channels.data() + std::size_t{instance} * 16, texels + offset, 16 * 4);
        }
        return Result::Ok;
    }, error);
    return result == Result::Ok;
}
#endif

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
