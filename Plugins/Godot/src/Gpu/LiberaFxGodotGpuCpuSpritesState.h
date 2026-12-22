// #151 fix 2b / #285: the private state of CpuSpriteGpu (LiberaFxGodotGpuCpuSprites.h), shared by
// LiberaFxGodotGpuCpuSprites.cpp (the render-thread chain) and LiberaFxGodotGpuCpuSpritesApi.cpp (the main-thread API).
#pragma once
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuSort.h"
#include "LiberaFxGodotGpuBatchUploads.h"
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "Shaders/LiberaGpuInstanceReach.h"
#include "Shaders/LiberaGpuRenderGraphBatch.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "liberafx/LiberaFX.h"

#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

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

// The compute pipelines every CPU sprite shares, made on the render thread; sharedCompute owns them (#304).
struct Pipelines final {
    RenderingDevice* device = nullptr;
    RID renderShader, renderPipeline, spriteShader, spritePipeline, channelShader, channelPipeline;
    // #265: the batch Render Graph (GpuRenderGraphBatch), compiled the first time a batch draws.
    RID batchShader, batchPipeline;
    // #265: copies a batch's particle values (float4 words) into its values texture (6 texels a value, 256 a row).
    RID valuesShader, valuesPipeline;
    RID modelShader, modelPipeline, mirrorShader, mirrorPipeline; // #285 stage 2, created with the first model
    RID reachShader, reachPipeline; // #310: gpu-instance-reach
    RID reachWorldShader, reachWorldPipeline; // #375: its MeasureWorld, the first time a draw passes World Offset
    GpuParticleSortPipelines sort;

    auto createValues(String& error) -> Result
    {
        if (valuesPipeline.is_valid()) return Result::Ok;
        return compute(R"(#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer Values { vec4 data[]; } values;
layout(set = 0, binding = 1, rgba32f) uniform restrict writeonly image2D target;
layout(push_constant, std430) uniform Constants { uint texels; uint rowGroups; uint pad0; uint pad1; } constants;
void main() {
    uint texel = gl_GlobalInvocationID.y * constants.rowGroups * 64u + gl_GlobalInvocationID.x;
    if (texel >= constants.texels) return;
    imageStore(target, ivec2(int(texel % 1536u), int(texel / 1536u)), values.data[texel]);
}
)", "batch values copy", valuesShader, valuesPipeline, error);
    }

    auto createBatch(String& error) -> Result
    {
        if (batchPipeline.is_valid()) return Result::Ok;
        return compute(liberafx::gpu::shaders::kLbGpuRenderGraphBatch, "batch Render Graph", batchShader, batchPipeline, error);
    }

    auto compute(const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
    {
        return sharedCompute(*device, source, String("LiberaFX CPU sprite ") + name, shader, pipeline, error) ? Result::Ok : Result::NotReady;
    }

    auto create(String& error) -> Result
    {
        auto result = compute(kLbRenderGraphSource, "Render Graph", renderShader, renderPipeline, error);
        if (result == Result::Ok) result = compute(kLbSpriteInstancesSource, "instance shader", spriteShader, spritePipeline, error);
        if (result == Result::Ok) result = compute(kLbSpriteChannelsSource, "channel shader", channelShader, channelPipeline, error);
        if (result == Result::Ok) result = compute(liberafx::gpu::shaders::kLbGpuInstanceReachMeasure, "reach shader", reachShader, reachPipeline, error);
        return result;
    }

    auto createReachWorld() -> bool
    {
        auto error = String{};
        return reachWorldPipeline.is_valid() || compute(liberafx::gpu::shaders::kLbGpuInstanceReachMeasureWorld, "World Offset reach shader",
            reachWorldShader, reachWorldPipeline, error) == Result::Ok;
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

// Render-thread work queue and resource helpers (LiberaFxGodotGpuCpuSprites.cpp).
auto decodeReach(const PackedByteArray& bytes) -> double;
auto taskLock() -> std::mutex&;
auto taskList() -> std::deque<std::function<void()>>&;
void drainTasks();
auto enqueue(std::function<void()> task) -> bool;
auto sharedPipelines() -> std::weak_ptr<Pipelines>&;
auto storage(RenderingDevice& device, std::uint64_t bytes) -> RID;
auto texture(RenderingDevice& device, RenderingDevice::DataFormat format, std::uint32_t width, std::uint32_t height) -> RID;
void freeRid(RenderingDevice& device, RID& rid, bool uniformSet = false);

} // namespace cpu_sprite_gpu_detail

using namespace cpu_sprite_gpu_detail;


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
    RID reachWord, reachUniforms, reachBuffer; // #310: the reduced reach (two words), its bindings and the instance buffer they name
    RID reachWorldUniforms; // #375
    std::atomic<bool> mirrorPending{false}, mirrorRead{false}, mirrored{false};
    GpuParticleSortResources sort;
    GpuParameterPass parameterPass; // #300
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
    // Auto bounds (cpu-particle-speed.md, "Bounds"): the 4-byte downloads in flight (at most two) and how far the drawn
    // instances reached past their frame's CPU position box (written by the download callback).
    mutable std::mutex lock;
    std::uint32_t pending = 0;
    liberafx::CpuSpriteGpuReachTracker reach;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    liberafx::CpuSpriteGpuBox reachPositions; // render thread: the box the word in reachWord was measured against
#endif

    auto parts() const -> std::uint32_t { return std::max(1u, config.parts); }
    auto sorted() const -> bool { return config.sortMode > 0 && config.sortMode < 5; }

    void releaseSized()
    {
        if (!device) return;
        releaseParameterPass(*device, parameterPass);
        for (auto* set : {&renderUniforms, &spriteUniforms, &channelUniforms, &batchUniforms, &modelUniforms, &mirrorUniforms,
                 &reachUniforms, &reachWorldUniforms})
            freeRid(*device, *set, true);
        freeRid(*device, segmentOf);
        boundBuffer = RID{};
        boundMirror = RID{};
        reachBuffer = RID{};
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
            for (auto* rid : {&packet, &renderParameters, &timeline, &spriteParameters, &segments, &modelParameters, &mirrorSeen, &reachWord})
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
            reachWord = storage(*device, 8);
            if (config.model)
            {
                modelParameters = device->uniform_buffer_create(kLbModelParameterBytes);
                mirrorSeen = storage(*device, 16);
            }
            if (!packet.is_valid() || !renderParameters.is_valid() || !spriteParameters.is_valid() || !timeline.is_valid() ||
                !reachWord.is_valid() ||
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
    void recordParameters(const CpuSpriteGpuFrame& frame, bool sortedFrame); // #300, after the instances
    // #310: the reach of the instances the pass before in this open compute list wrote, reduced to one word. beginReach
    // (before the list) clears the word and says whether a download is free; recordReach adds the pass; readReach (after
    // the list) queues the download. The instance buffer itself is never downloaded: on Direct3D 12 Godot's device is
    // lost when a buffer is read in two ways (a copy, then a draw) with no write in between (#312,
    // docs/design/cpu-particle-speed.md, "Download order").
    // #375: with World Offset a second word holds the longest one, because the material may move every vertex that far.
    auto worldOffsetSlot() const -> std::int32_t
    {
        if (!config.parameters) return -1; // the material reads none
        const auto& parameters = config.parameters->parameters;
        const auto port = parameters.port(liberafx::draw::kLbWorldOffsetChannel);
        return port < 0 ? -1 : parameters.blocks[static_cast<std::size_t>(port)].offset;
    }
    auto beginReach(const RID& buffer, const CpuSpriteGpuFrame& frame) -> bool;
    void recordReach(std::int64_t list, std::uint32_t instances, const CpuSpriteGpuFrame& frame);
    void readReach(const std::shared_ptr<State>& self);
};

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
