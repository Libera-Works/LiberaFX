// #139 GPU payloads through the C ABI (liberafx/Gpu.h).
#include "LbInteropInternal.h"
#include "LbInteropGpuSources.h"
#include "LbInteropMaterialParameters.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "liberafx/engine/Host/LbEffectPrograms.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <vector>

struct LiberaGpuPayload final {
    std::shared_ptr<const liberafx::gpu_payload::ScopePayload> shared; // #394: perhaps the one of the effect's plan
    const liberafx::gpu_payload::ScopePayload& payload;
    explicit LiberaGpuPayload(std::shared_ptr<const liberafx::gpu_payload::ScopePayload> value) : shared(std::move(value)), payload(*shared) {}
};

auto liberafx::interop_detail::gpuPayloadOf(LiberaGpuPayloadHandle handle) noexcept -> const gpu_payload::ScopePayload& { return handle->payload; }

namespace interop_gpu_payload_detail {
using namespace liberafx::gpu_payload;
using liberafx::draw::Bounds;
using liberafx::draw::Target;

template <typename T>
auto copyOut(const T& full, T* out) -> LiberaResult
{
    if (!out || out->structSize < sizeof(std::uint32_t)) return LIBERA_INVALID_ARGUMENT;
    const auto size = std::min<std::uint32_t>(out->structSize, sizeof(T));
    std::memcpy(out, &full, size);
    out->structSize = size;
    return LIBERA_OK;
}

auto copyBytes(const void* data, std::size_t count, std::size_t element, void* destination, std::uint64_t capacity,
    std::uint64_t* outCount) -> LiberaResult
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = count;
    if (count == 0) return LIBERA_OK;
    if (!destination || capacity < count) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, data, count * element);
    return LIBERA_OK;
}

auto copyText(const std::string& text, std::uint8_t* destination, std::uint64_t capacity, std::uint64_t* outCount)
    -> LiberaResult
{
    return copyBytes(text.data(), text.size(), 1, destination, capacity, outCount);
}

template <typename T>
auto at(const std::vector<T>& list, std::uint32_t index) -> const T*
{
    return index < list.size() ? &list[index] : nullptr;
}

auto program(LiberaGpuPayloadHandle handle, std::uint32_t index) -> const Program*
{
    return handle ? at(handle->payload.programs, index) : nullptr;
}

auto renderer(LiberaGpuPayloadHandle handle, std::uint32_t owner, std::uint32_t index) -> const Renderer*
{
    const auto* item = program(handle, owner);
    return item ? at(item->renderers, index) : nullptr;
}

auto topology(LiberaGpuPayloadHandle handle, std::uint32_t owner, std::uint32_t index) -> const TopologyDraw*
{
    const auto* item = program(handle, owner);
    return item ? at(item->topologyDraws, index) : nullptr;
}

auto missing(LiberaGpuPayloadHandle handle) -> LiberaResult
{
    return handle ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
}

void copyRows(std::uint8_t (*out)[16], const Id* rows, std::size_t count)
{
    for (auto row = std::size_t{}; row < count; ++row) std::memcpy(out[row], rows[row].data(), 16);
}

template <typename Info>
void copyTarget(const Target& target, Info& full)
{
    full.targetKind = static_cast<std::uint32_t>(target.kind);
    full.slotBlend = static_cast<std::uint32_t>(target.blend);
    full.sortGroup = target.group;
    full.globalOrder = target.globalOrder;
    full.order = target.order;
}

template <typename Info>
void copyBounds(const Bounds& bounds, Info& full)
{
    full.boundsMode = static_cast<std::uint32_t>(bounds.mode);
    full.boundsPadding = bounds.padding;
    std::copy(bounds.center.begin(), bounds.center.end(), full.boundsCenter);
    std::copy(bounds.extent.begin(), bounds.extent.end(), full.boundsExtent);
}

template <typename Node>
void copyForces(const Node* nodes, std::uint32_t count, LiberaGpuFluidForce* out)
{
    for (auto index = 0u; index < count && index < 8u; ++index)
    {
        const auto& node = nodes[index];
        auto& force = out[index];
        force.kind = node.kind;
        force.x = node.x;
        force.y = node.y;
        if constexpr (std::is_same_v<Node, liberafx::gpu::Fluid3DForceNode>) force.z = node.z;
        force.strength = node.strength;
        force.frequency = node.frequency;
        force.seed = node.seed;
        force.octaves = node.octaves;
        force.inputA = node.inputA;
        force.inputB = node.inputB;
        force.roughness = node.roughness;
        force.animationSpeed = node.animationSpeed;
    }
}

auto drawInputs(const Renderer& item, std::uint32_t list) -> const std::vector<liberafx::draw::Input>*
{
    if (list == LIBERA_DRAW_LIST_INPUTS) return &item.inputs;
    if (list == LIBERA_DRAW_LIST_MODEL_INPUTS && item.model) return &item.model->inputs;
    return nullptr;
}
auto drawMaterials(const Renderer& item, std::uint32_t list) -> const std::vector<liberafx::draw::MaterialSlot>*
{
    if (list == LIBERA_DRAW_LIST_MATERIALS) return &item.materials;
    if (list == LIBERA_DRAW_LIST_MODEL_MATERIALS && item.model) return &item.model->materials;
    return nullptr;
}
auto drawTextures(const Renderer& item, std::uint32_t list) -> const std::vector<liberafx::draw::Texture>*
{
    if (list == LIBERA_DRAW_LIST_TEXTURES) return &item.textures;
    if (list == LIBERA_DRAW_LIST_MODEL_TEXTURES && item.model) return &item.model->textures;
    return nullptr;
}
// #181: a ribbon's Engine Material has no model lists.
auto drawInputs(const TopologyDraw& item, std::uint32_t list) -> const std::vector<liberafx::draw::Input>*
{
    return list == LIBERA_DRAW_LIST_INPUTS ? &item.inputs : nullptr;
}
auto drawMaterials(const TopologyDraw& item, std::uint32_t list) -> const std::vector<liberafx::draw::MaterialSlot>*
{
    return list == LIBERA_DRAW_LIST_MATERIALS ? &item.materials : nullptr;
}
auto drawTextures(const TopologyDraw& item, std::uint32_t list) -> const std::vector<liberafx::draw::Texture>*
{
    return list == LIBERA_DRAW_LIST_TEXTURES ? &item.textures : nullptr;
}

// A renderer's or topology draw's list entries (libera_gpu_payload_renderer_* / topology_*).
template <class Item>
auto listInput(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry, LiberaDrawInput* input)
    -> LiberaResult;
template <class Item>
auto listResource(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry,
    LiberaDrawResource* resource) -> LiberaResult;
template <class Item>
auto listString(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry, std::uint32_t part,
    std::uint8_t* destination, std::uint64_t capacity, std::uint64_t* outByteCount) -> LiberaResult;

template <class Item>
auto listInput(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry, LiberaDrawInput* input)
    -> LiberaResult
{
    const auto* inputs = item ? drawInputs(*item, list) : nullptr;
    if (!inputs || entry >= inputs->size()) return missing(payload);
    const auto& value = (*inputs)[entry];
    auto full = LiberaDrawInput{};
    full.structSize = sizeof(full);
    full.width = value.width;
    full.sourceComponent = value.sourceComponent;
    full.hasSource = value.source ? 1u : 0u;
    full.hasParameter = value.parameter ? 1u : 0u;
    if (value.source) std::memcpy(full.source, value.source->data(), 16);
    std::copy(value.defaults.begin(), value.defaults.end(), full.defaults);
    if (value.parameter)
    {
        full.parameterVector = value.parameter->vector ? 1u : 0u;
        full.parameterSlot = value.parameter->slot;
        full.parameterAssociation = value.parameter->association;
        full.parameterIndex = value.parameter->index;
    }
    return copyOut(full, input);
}

template <class Item>
auto listResource(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry,
    LiberaDrawResource* resource) -> LiberaResult
{
    if (!item) return missing(payload);
    auto full = LiberaDrawResource{};
    full.structSize = sizeof(full);
    if (const auto* materials = drawMaterials(*item, list))
    {
        if (entry >= materials->size()) return LIBERA_INVALID_ARGUMENT;
        full.slot = (*materials)[entry].slot;
        return copyOut(full, resource);
    }
    const auto* textures = drawTextures(*item, list);
    if (!textures || entry >= textures->size()) return LIBERA_INVALID_ARGUMENT;
    const auto& texture = (*textures)[entry];
    full.slot = texture.slot;
    full.association = texture.association;
    full.index = texture.index;
    return copyOut(full, resource);
}

template <class Item>
auto listString(LiberaGpuPayloadHandle payload, const Item* item, std::uint32_t list, std::uint32_t entry, std::uint32_t part,
    std::uint8_t* destination, std::uint64_t capacity, std::uint64_t* outByteCount) -> LiberaResult
{
    if (!item) return missing(payload);
    if (const auto* inputs = drawInputs(*item, list); inputs && entry < inputs->size())
    {
        const auto& input = (*inputs)[entry];
        if (part == 0) return copyText(input.id, destination, capacity, outByteCount);
        if (part == 1) return copyText(input.parameter ? input.parameter->name : std::string{}, destination, capacity, outByteCount);
    }
    if (const auto* materials = drawMaterials(*item, list); materials && entry < materials->size() && part == 0)
        return copyText((*materials)[entry].path, destination, capacity, outByteCount);
    if (const auto* textures = drawTextures(*item, list); textures && entry < textures->size() && part <= 1)
        return copyText(part == 0 ? (*textures)[entry].name : (*textures)[entry].path, destination, capacity, outByteCount);
    return LIBERA_INVALID_ARGUMENT;
}

void writeMessage(const std::string& text, char* message, uint64_t capacity)
{
    if (!message || !capacity) return;
    const auto length = std::min<std::size_t>(text.size(), static_cast<std::size_t>(capacity - 1));
    std::memcpy(message, text.data(), length);
    message[length] = '\0';
}

// read(out, error): hands out what it read, or writes the reason.
template <class Read>
auto handOut(LiberaGpuPayloadHandle* outPayload, char* message, uint64_t messageCapacity, Read&& read) noexcept -> LiberaResult
{
    auto error = liberafx::draw::DescribeError{};
    auto result = liberafx::Result::InsufficientWork;
    try
    {
        auto shared = std::shared_ptr<const ScopePayload>{};
        result = read(shared, error);
        if (result == liberafx::Result::Ok)
        {
            *outPayload = new LiberaGpuPayload{std::move(shared)};
            return LIBERA_OK;
        }
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
    writeMessage(error.message, message, messageCapacity);
    return static_cast<LiberaResult>(result);
}
} // namespace interop_gpu_payload_detail
using namespace interop_gpu_payload_detail;

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_read(const uint8_t* gpu, uint64_t gpuBytes, const uint8_t* renderConfiguration, uint64_t renderConfigurationBytes,
    uint32_t featureLevel, LiberaGpuPayloadHandle* outPayload, char* message, uint64_t messageCapacity)
{
    if (!outPayload) return LIBERA_INVALID_ARGUMENT;
    *outPayload = nullptr;
    if (message && messageCapacity) message[0] = '\0';
    if ((!gpu && gpuBytes) || (!renderConfiguration && renderConfigurationBytes) ||
        gpuBytes > SIZE_MAX || renderConfigurationBytes > SIZE_MAX ||
        featureLevel > liberafx::levels::kLbMaxFeatureLevel)
        return LIBERA_INVALID_ARGUMENT;
    const auto source = ScopeSource{gpu, static_cast<std::size_t>(gpuBytes), renderConfiguration, static_cast<std::size_t>(renderConfigurationBytes), featureLevel};
    return handOut(outPayload, message, messageCapacity, [&](auto& shared, auto& error) {
        auto payload = std::make_shared<ScopePayload>();
        const auto result = readGpuPayload(source, *payload, &error);
        shared = std::move(payload);
        return result;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_payload(LiberaSpawnableHostHandle host, uint32_t scope, uint32_t featureLevel,
    LiberaGpuPayloadHandle* outPayload, char* message, uint64_t messageCapacity)
{
    if (!outPayload) return LIBERA_INVALID_ARGUMENT;
    *outPayload = nullptr;
    if (message && messageCapacity) message[0] = '\0';
    if (featureLevel > liberafx::levels::kLbMaxFeatureLevel) return LIBERA_INVALID_ARGUMENT;
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    if (const auto found = liberafx::interop_detail::hostPlan(host, plan); found != LIBERA_OK) return found;
    return handOut(outPayload, message, messageCapacity,
        [&](auto& shared, auto& error) { return plan->gpu(scope, featureLevel, shared, &error); });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_programs(LiberaSpawnableHostHandle host, uint32_t featureLevel, uint32_t options,
    uint32_t outKernels[], uint32_t count)
{
    constexpr auto known = static_cast<std::uint32_t>(LIBERA_GPU_PROGRAMS_CPU_DRAWS | LIBERA_GPU_PROGRAMS_BATCHES | LIBERA_GPU_PROGRAMS_CPU_TOPOLOGIES |
        LIBERA_GPU_PROGRAMS_STRIP_PIXELS);
    if (!outKernels || count < liberafx::host::kLbProgramModules || (options & ~known) != 0 || featureLevel > liberafx::levels::kLbMaxFeatureLevel)
        return LIBERA_INVALID_ARGUMENT;
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    if (const auto found = liberafx::interop_detail::hostPlan(host, plan); found != LIBERA_OK) return found;
    try
    {
        const auto programs = liberafx::host::effectPrograms(*plan, {featureLevel, (options & LIBERA_GPU_PROGRAMS_CPU_DRAWS) != 0,
            (options & LIBERA_GPU_PROGRAMS_BATCHES) != 0, (options & LIBERA_GPU_PROGRAMS_CPU_TOPOLOGIES) != 0,
            (options & LIBERA_GPU_PROGRAMS_STRIP_PIXELS) != 0});
        std::fill(std::copy(programs.kernels.begin(), programs.kernels.end(), outKernels), outKernels + count, 0u);
        return LIBERA_OK;
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_unprepared_text(LiberaSpawnableHostHandle host, uint32_t featureLevel, const char* asset,
    const char* call, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!asset || !call || !outByteCount || (!destination && capacity != 0) || featureLevel > liberafx::levels::kLbMaxFeatureLevel) return LIBERA_INVALID_ARGUMENT;
    *outByteCount = 0;
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    if (const auto found = liberafx::interop_detail::hostPlan(host, plan); found != LIBERA_OK) return found;
    try
    {
        const auto message = liberafx::host::unpreparedText(*plan, featureLevel, asset, call);
        *outByteCount = message.size();
        if (!destination) return LIBERA_OK;
        if (capacity < message.size()) return LIBERA_INSUFFICIENT_WORK;
        std::copy(message.begin(), message.end(), destination);
        return LIBERA_OK;
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

void LIBERA_INTEROP_CALL libera_gpu_payload_destroy(LiberaGpuPayloadHandle payload)
{
    delete payload;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_info(LiberaGpuPayloadHandle payload, LiberaGpuPayloadInfo* info)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto& scope = payload->payload;
    auto full = LiberaGpuPayloadInfo{};
    full.structSize = sizeof(full);
    full.containerCount = static_cast<std::uint32_t>(scope.containers.size());
    full.programCount = static_cast<std::uint32_t>(scope.programs.size());
    full.fluid2DCount = static_cast<std::uint32_t>(scope.fluids2D.size());
    full.fluid3DCount = static_cast<std::uint32_t>(scope.fluids3D.size());
    full.generatedDrawBindingCount = static_cast<std::uint32_t>(scope.generatedDrawBindings.size());
    full.ancestorProducerCount = static_cast<std::uint32_t>(scope.ancestorProducers.size());
    full.parentScopeCount = static_cast<std::uint32_t>(scope.parentScopes.size());
    full.sortGroupCount = static_cast<std::uint32_t>(std::min<std::size_t>(scope.sortGroups.size(), 16));
    for (auto index = 0u; index < full.sortGroupCount; ++index) full.sortGroupGlobalOrder[index] = scope.sortGroups[index];
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_program(LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuProgramInfo* info)
{
    const auto* item = program(payload, index);
    if (!item) return missing(payload);
    auto full = LiberaGpuProgramInfo{};
    full.structSize = sizeof(full);
    full.flags = (item->spawnRate ? LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE : 0u) |
        (item->dynamicSpawnRate ? LIBERA_GPU_PROGRAM_DYNAMIC_SPAWN_RATE : 0u) |
        (item->fieldSource ? LIBERA_GPU_PROGRAM_HAS_FIELD_SOURCE : 0u) |
        (item->drawMatrix ? LIBERA_GPU_PROGRAM_HAS_DRAW_MATRIX : 0u) | (item->emitterMatrix ? LIBERA_GPU_PROGRAM_HAS_EMITTER_MATRIX : 0u) |
        (item->discontinuity ? LIBERA_GPU_PROGRAM_HAS_DISCONTINUITY : 0u) | (item->burstTrigger ? LIBERA_GPU_PROGRAM_HAS_BURST_TRIGGER : 0u) |
        (item->eventSpawn ? LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN : 0u);
    std::memcpy(full.nodeId, item->nodeId.data(), 16);
    full.capacity = item->capacity;
    full.batchFallback = static_cast<uint32_t>(liberafx::gpu_batch::programFallback(*item)); // #274
    full.particleLayout = item->particleLayout;
    full.spawnRate = item->spawnRate.value_or(0.0);
    std::memcpy(full.spawnRateSource, item->spawnRateSource.data(), 16);
    full.spawnRateComponent = item->spawnRateComponent;
    full.resourceCount = static_cast<std::uint32_t>(item->resources.size());
    full.rendererCount = static_cast<std::uint32_t>(item->renderers.size());
    full.topologyDrawCount = static_cast<std::uint32_t>(item->topologyDraws.size());
    full.particleFieldCount = static_cast<std::uint32_t>(item->particleFields.size());
    full.pointSetPublishCount = static_cast<std::uint32_t>(item->pointSetPublishes.size());
    full.nodePackCount = static_cast<std::uint32_t>(item->nodePacks.size());
    full.constraintCount = static_cast<std::uint32_t>(item->constraints.size());
    if (item->eventSpawn)
    {
        full.eventSpawnSet = item->eventSpawn->set;
        full.eventSpawnPerEvent = item->eventSpawn->perEvent;
    }
    if (item->fieldSource)
    {
        full.fieldSourceTagCount = static_cast<std::uint32_t>(item->fieldSource->tags.size());
        full.fieldSourceSlots = item->fieldSource->slots;
        full.fieldSourceCell = item->fieldSource->cell;
    }
    if (item->drawMatrix) copyRows(full.drawMatrixRows, item->drawMatrix->data(), 4);
    if (item->emitterMatrix) copyRows(full.emitterMatrixRows, item->emitterMatrix->data(), 4);
    if (item->discontinuity) copyRows(full.discontinuityRows, item->discontinuity->data(), 6);
    if (item->burstTrigger)
    {
        std::memcpy(full.burstCountNode, item->burstTrigger->countNode.data(), 16);
        std::memcpy(full.burstValueNode, item->burstTrigger->valueNode.data(), 16);
    }
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_constraints(
    LiberaGpuPayloadHandle payload, uint32_t index, uint32_t constraint, LiberaGpuConstraints* constraints)
{
    const auto* item = program(payload, index);
    if (!item || constraint >= item->constraints.size()) return missing(payload);
    const auto& c = item->constraints[constraint];
    auto full = LiberaGpuConstraints{sizeof(LiberaGpuConstraints), c.iterations, c.substeps, c.compliance, c.bendCompliance,
        c.damping, c.breakStretch, c.collideRadius, c.collideFriction, c.shapeCount, {}, c.idOffset, c.prevOffset, c.linkOffset,
        c.restOffset, c.invMassOffset, c.restScaleOffset, c.tensionOffset, c.scratchFloat4PerParticle, c.linkWordsPerParticle};
    std::copy(c.shapes.begin(), c.shapes.end(), full.shapes);
    return copyOut(full, constraints);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_kernel(
    LiberaGpuPayloadHandle payload, uint32_t index, uint32_t stage, LiberaGpuKernelInfo* info)
{
    const auto* item = program(payload, index);
    if (!item || stage > 1) return missing(payload);
    const auto& kernel = item->kernels[stage];
    auto full = LiberaGpuKernelInfo{sizeof(LiberaGpuKernelInfo), kernel.instructions, kernel.registers, kernel.threadsX,
        kernel.dispatchGroupsX, static_cast<std::uint32_t>(kernel.packet.size())};
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_resource(
    LiberaGpuPayloadHandle payload, uint32_t index, uint32_t slot, LiberaGpuResourceInfo* info)
{
    const auto* item = program(payload, index);
    const auto* resource = item ? at(item->resources, slot) : nullptr;
    if (!resource) return missing(payload);
    auto full = LiberaGpuResourceInfo{};
    full.structSize = sizeof(full);
    full.kind = static_cast<std::uint32_t>(resource->kind);
    full.slot = resource->slot;
    full.flags = (resource->producer ? LIBERA_GPU_RESOURCE_GENERATED : 0u);
    full.stages = resource->stages;
    full.output = static_cast<std::uint32_t>(resource->output);
    if (resource->producer) std::memcpy(full.producer, resource->producer->data(), 16);
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t index, LiberaGpuRendererInfo* info)
{
    const auto* item = renderer(payload, owner, index);
    if (!item) return missing(payload);
    auto full = LiberaGpuRendererInfo{};
    full.structSize = sizeof(full);
    full.kind = static_cast<std::uint32_t>(item->kind);
    full.flags = (item->frameBlend ? LIBERA_GPU_RENDERER_FRAME_BLEND : 0u) |
        (item->castShadows ? LIBERA_GPU_RENDERER_CAST_SHADOWS : 0u) |
        (item->spriteAnimation ? LIBERA_GPU_RENDERER_HAS_SPRITE_ANIMATION : 0u) |
        (item->proceduralMaterial ? LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MATERIAL : 0u) |
        (item->model ? LIBERA_GPU_RENDERER_HAS_MODEL : 0u) |
        (item->bounds ? LIBERA_GPU_RENDERER_HAS_BOUNDS : 0u) |
        (item->proceduralModel ? LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MODEL : 0u);
    full.sizeScale = item->sizeScale;
    copyTarget(item->target, full);
    copyBounds(item->bounds.value_or(Bounds{}), full);
    full.renderStride = item->renderGraph.stride;
    full.renderInstructions = item->renderGraph.instructions;
    full.renderRegisters = item->renderGraph.registers;
    std::copy(item->renderGraph.slots.begin(), item->renderGraph.slots.end(), full.renderSlots);
    full.metaballMaxGridResolution = item->metaball.maxGridResolution;
    full.sortMode = static_cast<std::uint32_t>(item->sortMode);
    full.sortMethod = static_cast<std::uint32_t>(item->sortMethod);
    full.sortResolution = item->sortResolution;
    full.viewDependent = item->viewDependent; // #285
    full.metaballIsoLevel = item->metaball.isoLevel;
    full.metaballVoxelSize = item->metaball.voxelSize;
    full.decalMaxAngle = item->decal.maxAngle;
    full.lightType = static_cast<std::uint32_t>(item->light.type);
    full.lightMaximum = item->light.maximum;
    if (item->spriteAnimation)
    {
        full.spriteAnimationVersion = item->spriteAnimation->version;
        full.spriteAnimationPartCount = item->spriteAnimation->partCount;
    }
    if (item->proceduralMaterial) std::memcpy(full.proceduralMaterial, item->proceduralMaterial->data(), 16);
    if (item->proceduralModel) std::memcpy(full.proceduralModel, item->proceduralModel->data(), 16);
    full.materialCount = static_cast<std::uint32_t>(item->materials.size());
    full.textureCount = static_cast<std::uint32_t>(item->textures.size());
    full.inputCount = static_cast<std::uint32_t>(item->inputs.size());
    if (item->model)
    {
        full.modelMaterialCount = static_cast<std::uint32_t>(item->model->materials.size());
        full.modelTextureCount = static_cast<std::uint32_t>(item->model->textures.size());
        full.modelInputCount = static_cast<std::uint32_t>(item->model->inputs.size());
    }
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_input(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, LiberaDrawInput* input)
{
    return listInput(payload, renderer(payload, owner, index), list, entry, input);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_resource(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, LiberaDrawResource* resource)
{
    return listResource(payload, renderer(payload, owner, index), list, entry, resource);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_renderer_list_string(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, uint32_t part, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount)
{
    return listString(payload, renderer(payload, owner, index), list, entry, part, destination, capacity, outByteCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_input(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, LiberaDrawInput* input)
{
    return listInput(payload, topology(payload, owner, index), list, entry, input);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_resource(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, LiberaDrawResource* resource)
{
    return listResource(payload, topology(payload, owner, index), list, entry, resource);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology_list_string(LiberaGpuPayloadHandle payload, uint32_t owner,
    uint32_t index, uint32_t list, uint32_t entry, uint32_t part, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount)
{
    return listString(payload, topology(payload, owner, index), list, entry, part, destination, capacity, outByteCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_topology(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t index, LiberaGpuTopologyInfo* info)
{
    const auto* draw = topology(payload, owner, index);
    if (!draw) return missing(payload);
    auto full = LiberaGpuTopologyInfo{};
    full.structSize = sizeof(full);
    full.rule = static_cast<std::uint32_t>(draw->rule);
    full.flags = (draw->includeSelf ? LIBERA_GPU_TOPOLOGY_INCLUDE_SELF : 0u) | (draw->cameraFacing ? LIBERA_GPU_TOPOLOGY_CAMERA_FACING : 0u) |
        (draw->crossRibbon ? LIBERA_GPU_TOPOLOGY_CROSS_RIBBON : 0u) |
        (draw->custom ? LIBERA_GPU_TOPOLOGY_HAS_CUSTOM : 0u) | (draw->custom && draw->custom->wrap ? LIBERA_GPU_TOPOLOGY_CUSTOM_WRAP : 0u) |
        (draw->renderGraph ? LIBERA_GPU_TOPOLOGY_HAS_RENDER_GRAPH : 0u) | (draw->drawMatrix ? LIBERA_GPU_TOPOLOGY_HAS_DRAW_MATRIX : 0u) |
        (draw->bounds ? LIBERA_GPU_TOPOLOGY_HAS_BOUNDS : 0u) | (draw->publishOnly ? LIBERA_GPU_TOPOLOGY_PUBLISH_ONLY : 0u) |
        (draw->proceduralMaterial ? LIBERA_GPU_TOPOLOGY_HAS_PROCEDURAL_MATERIAL : 0u) | (draw->loop ? LIBERA_GPU_TOPOLOGY_LOOP : 0u) |
        (draw->links != 0 ? LIBERA_GPU_TOPOLOGY_LINKS : 0u) | (draw->links == 2 ? LIBERA_GPU_TOPOLOGY_LINKS_BEND : 0u) |
        (draw->direct ? LIBERA_GPU_TOPOLOGY_DIRECT : 0u) | (draw->look ? LIBERA_GPU_TOPOLOGY_HAS_LOOK : 0u);
    if (draw->proceduralMaterial) std::memcpy(full.proceduralMaterial, draw->proceduralMaterial->data(), 16);
    full.materialCount = static_cast<std::uint32_t>(draw->materials.size());
    full.textureCount = static_cast<std::uint32_t>(draw->textures.size());
    full.inputCount = static_cast<std::uint32_t>(draw->inputs.size());
    full.surfaceVertices = draw->surface() ? draw->surfaceVertices(program(payload, owner)->capacity) : 0u;
    full.viewDependent = draw->viewDependent; // #285
    std::memcpy(full.nodeId, draw->nodeId.data(), 16);
    full.trailPoints = draw->trailPoints;
    full.subdivisions = draw->subdivisions;
    full.curve = draw->curve;
    full.constraint = draw->constraint;
    full.group = draw->group;
    full.surfaceSet = draw->surfaceSet;
    full.valueRows = draw->valueRows;
    full.maxNeighbors = draw->maxNeighbors;
    full.metric = draw->metric;
    full.falloff = draw->falloff;
    full.aggregate = draw->aggregate;
    full.passes = draw->passes;
    full.uvMode = draw->uvMode;
    full.radius = draw->radius;
    full.maxDistance = draw->maxDistance;
    full.blendWeight = draw->blendWeight;
    full.filterLength = draw->filterLength;
    full.maxAge = draw->maxAge;
    full.maxSegment = draw->maxSegment;
    full.tailWidth = draw->tailWidth;
    full.tailAlpha = draw->tailAlpha;
    full.minDistance = draw->minDistance;
    full.width = draw->width;
    full.sizeScale = draw->sizeScale;
    full.maxLength = draw->maxLength;
    full.exposureCompensation = draw->exposureCompensation;
    std::copy(draw->uv.begin(), draw->uv.end(), full.uv);
    std::copy(draw->center.begin(), draw->center.end(), full.center);
    std::copy(draw->up.begin(), draw->up.end(), full.up);
    std::copy(draw->tint.begin(), draw->tint.end(), full.tint);
    if (draw->custom)
    {
        full.customStride = draw->custom->stride;
        full.customLinkTo = draw->custom->linkTo;
        full.customWidth = draw->custom->width;
        full.customColor = draw->custom->color;
        full.customInstructions = draw->custom->instructions;
        full.customRegisters = draw->custom->registers;
        full.customInputCount = static_cast<std::uint32_t>(draw->custom->inputs.size());
    }
    if (draw->renderGraph)
    {
        full.renderInstructions = draw->renderGraph->instructions;
        full.renderRegisters = draw->renderGraph->registers;
        full.renderStride = draw->renderGraph->stride;
    }
    if (draw->drawMatrix) copyRows(full.drawMatrixRows, draw->drawMatrix->data(), 4);
    if (draw->look) copyRows(full.lookNodes, draw->look->data(), 2);
    copyTarget(draw->target, full);
    copyBounds(draw->bounds.value_or(Bounds{}), full);
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_particle_field(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t index, LiberaGpuParticleField* field)
{
    const auto* item = program(payload, owner);
    const auto* row = item ? at(item->particleFields, index) : nullptr;
    if (!row) return missing(payload);
    auto full = LiberaGpuParticleField{};
    full.structSize = sizeof(full);
    full.field = row->field;
    full.channel = row->channel;
    full.customOffset = row->customOffset;
    full.customWidth = row->customWidth;
    std::copy(row->dims.begin(), row->dims.end(), full.dims);
    std::copy(row->boxMin.begin(), row->boxMin.end(), full.boxMin);
    full.cell = row->cell;
    return copyOut(full, field);
}

namespace interop_gpu_payload_detail {
auto copyPublish(const PointSetPublish& row, LiberaGpuPointSetPublish* publish) -> LiberaResult
{
    auto full = LiberaGpuPointSetPublish{};
    full.structSize = sizeof(full);
    full.set = row.set;
    full.topology = row.topology;
    full.points = row.points;
    full.primitives = row.primitives;
    full.slots = row.slots;
    full.regionWords = row.regionWords;
    full.scratchWords = row.scratchWords;
    full.events = row.events;
    return copyOut(full, publish);
}
} // namespace interop_gpu_payload_detail

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_point_set_publish(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t index, LiberaGpuPointSetPublish* publish)
{
    const auto* item = program(payload, owner);
    const auto* row = item ? at(item->pointSetPublishes, index) : nullptr;
    return row ? copyPublish(*row, publish) : missing(payload);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid3d_events(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t index, LiberaGpuPointSetPublish* publish, float* amount, float* fromSpeed, uint32_t* foam)
{
    const auto* fluid = payload ? at(payload->payload.fluids3D, owner) : nullptr;
    const auto* row = fluid ? at(fluid->surfaceEvents, index) : nullptr;
    if (!row) return missing(payload);
    if (!amount || !fromSpeed || !foam) return LIBERA_INVALID_ARGUMENT;
    *amount = row->events.amount;
    *fromSpeed = row->events.fromSpeed;
    *foam = row->events.foam;
    return copyPublish(row->publish, publish);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid(
    LiberaGpuPayloadHandle payload, uint32_t volume, uint32_t index, LiberaGpuFluidInfo* info)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto* plane = volume == 0 ? at(payload->payload.fluids2D, index) : nullptr;
    const auto* box = volume == 1 ? at(payload->payload.fluids3D, index) : nullptr;
    if (!plane && !box) return LIBERA_INVALID_ARGUMENT;
    auto full = LiberaGpuFluidInfo{};
    full.structSize = sizeof(full);
    const auto& drawMatrix = plane ? plane->drawMatrix : box->drawMatrix;
    const auto& field = plane ? plane->field : box->field;
    std::memcpy(full.nodeId, (plane ? plane->nodeId : box->nodeId).data(), 16);
    full.flags = (drawMatrix ? LIBERA_GPU_FLUID_HAS_DRAW_MATRIX : 0u) | (plane && plane->automaticPlane ? LIBERA_GPU_FLUID_AUTOMATIC_PLANE : 0u) |
        (box && box->fieldSource ? LIBERA_GPU_FLUID_HAS_FIELD_SOURCE : 0u);
    full.sizeScale = plane ? plane->sizeScale : 0.0;
    if (drawMatrix) copyRows(full.drawMatrixRows, drawMatrix->data(), 4);
    full.fieldTagCount = static_cast<std::uint32_t>(field.tags.size());
    full.fieldFactor = field.grid.factor;
    std::copy(std::begin(field.grid.dims), std::end(field.grid.dims), full.fieldDims);
    std::copy(std::begin(field.grid.boxMin), std::end(field.grid.boxMin), full.fieldBoxMin);
    std::copy(std::begin(field.grid.boxSize), std::end(field.grid.boxSize), full.fieldBoxSize);
    std::copy(std::begin(field.gpuGrid.dims), std::end(field.gpuGrid.dims), full.fieldGpuDims);
    full.surfaceEventCount = box ? static_cast<std::uint32_t>(box->surfaceEvents.size()) : 0u;
    std::copy(std::begin(field.gpuGrid.boxMin), std::end(field.gpuGrid.boxMin), full.fieldGpuBoxMin);
    std::copy(std::begin(field.gpuGrid.boxSize), std::end(field.gpuGrid.boxSize), full.fieldGpuBoxSize);
    if (box && box->fieldSource)
    {
        full.fieldSourceTagCount = static_cast<std::uint32_t>(box->fieldSource->tags.size());
        full.fieldSourceSlots = box->fieldSource->slots;
        full.fieldSourceCell = box->fieldSource->cell;
    }
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid2d_settings(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuFluid2DSettings* settings)
{
    const auto* fluid = payload ? at(payload->payload.fluids2D, index) : nullptr;
    if (!fluid) return missing(payload);
    const auto& s = fluid->settings;
    auto full = LiberaGpuFluid2DSettings{};
    full.structSize = sizeof(full);
    full.version = s.version;
    full.width = s.width;
    full.height = s.height;
    full.pressureIterations = s.pressureIterations;
    full.maximumSubsteps = s.maximumSubsteps;
    full.sourceEnabled = s.sourceEnabled ? 1u : 0u;
    full.sourceSetsSpeed = s.sourceSetsSpeed ? 1u : 0u;
    full.model = s.model;
    full.domainWidth = s.domainWidth;
    full.domainHeight = s.domainHeight;
    full.maximumStep = s.maximumStep;
    full.velocityDissipation = s.velocityDissipation;
    full.densityDissipation = s.densityDissipation;
    full.sourceX = s.sourceX;
    full.sourceY = s.sourceY;
    full.sourceRadius = s.sourceRadius;
    full.sourceDensity = s.sourceDensity;
    full.sourceVelocityX = s.sourceVelocityX;
    full.sourceVelocityY = s.sourceVelocityY;
    full.buoyancy = s.buoyancy;
    full.vorticity = s.vorticity;
    full.gravity = s.gravity;
    full.initialWaterDepth = s.initialWaterDepth;
    full.maximumWaterSpeed = s.maximumWaterSpeed;
    full.fuelBurnRate = s.fuelBurnRate;
    full.ignitionTemperature = s.ignitionTemperature;
    full.heatYield = s.heatYield;
    full.coolingRate = s.coolingRate;
    full.sourceTemperature = s.sourceTemperature;
    full.colorR = s.colorR;
    full.colorG = s.colorG;
    full.colorB = s.colorB;
    full.colorA = s.colorA;
    full.exposureCompensation = s.exposureCompensation;
    full.fieldDepth = s.fieldDepth;
    full.sourceRing = s.sourceRing;
    full.drainX = s.drainX;
    full.drainY = s.drainY;
    full.drainRadius = s.drainRadius;
    full.drainStrength = s.drainStrength;
    full.forceCount = s.forceCount;
    full.pushedBy = s.pushedBy;
    full.stepOrder = s.stepOrder;
    full.inLoop = s.inLoop;
    copyForces(s.forces.data(), s.forceCount, full.forces);
    return copyOut(full, settings);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid3d_settings(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuFluid3DSettings* settings)
{
    const auto* fluid = payload ? at(payload->payload.fluids3D, index) : nullptr;
    if (!fluid) return missing(payload);
    const auto& s = fluid->settings;
    auto full = LiberaGpuFluid3DSettings{};
    full.structSize = sizeof(full);
    full.version = s.version;
    full.model = s.model;
    full.width = s.width;
    full.height = s.height;
    full.depth = s.depth;
    full.pressureIterations = s.pressureIterations;
    full.maximumSubsteps = s.maximumSubsteps;
    full.sourceEnabled = s.sourceEnabled ? 1u : 0u;
    full.sourceSetsSpeed = s.sourceSetsSpeed ? 1u : 0u;
    full.marchSteps = s.marchSteps;
    full.domainWidth = s.domainWidth;
    full.domainHeight = s.domainHeight;
    full.domainDepth = s.domainDepth;
    full.maximumStep = s.maximumStep;
    full.velocityDissipation = s.velocityDissipation;
    full.densityDissipation = s.densityDissipation;
    full.buoyancy = s.buoyancy;
    full.vorticity = s.vorticity;
    full.sourceX = s.sourceX;
    full.sourceY = s.sourceY;
    full.sourceZ = s.sourceZ;
    full.sourceRadius = s.sourceRadius;
    full.sourceAmount = s.sourceAmount;
    full.sourceVelocityX = s.sourceVelocityX;
    full.sourceVelocityY = s.sourceVelocityY;
    full.sourceVelocityZ = s.sourceVelocityZ;
    full.fuelBurnRate = s.fuelBurnRate;
    full.ignitionTemperature = s.ignitionTemperature;
    full.heatYield = s.heatYield;
    full.coolingRate = s.coolingRate;
    full.sourceTemperature = s.sourceTemperature;
    full.gravity = s.gravity;
    full.initialWaterLevel = s.initialWaterLevel;
    full.maximumWaterSpeed = s.maximumWaterSpeed;
    full.colorR = s.colorR;
    full.colorG = s.colorG;
    full.colorB = s.colorB;
    full.colorA = s.colorA;
    full.absorption = s.absorption;
    full.emission = s.emission;
    full.foam = s.foam;
    full.publishThreshold = s.publishThreshold;
    full.exposureCompensation = s.exposureCompensation;
    full.forceCount = s.forceCount;
    full.pushedBy = s.pushedBy;
    full.stepOrder = s.stepOrder;
    full.inLoop = s.inLoop;
    copyForces(s.forces.data(), s.forceCount, full.forces);
    static_assert(sizeof(full.light) == sizeof(s.light)); // the same layout: LbInteropFluid.cpp
    std::memcpy(&full.light, &s.light, sizeof(full.light));
    full.sourceSeconds = s.sourceSeconds;
    full.filledBy = s.filledBy;
    full.fillAmount = s.fillAmount;
    full.fillErosion = s.fillErosion;
    full.fillErosionSize = s.fillErosionSize;
    full.still = s.still;
    return copyOut(full, settings);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_generated_draw_binding(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuGeneratedDrawBinding* binding)
{
    const auto* item = payload ? at(payload->payload.generatedDrawBindings, index) : nullptr;
    if (!item) return missing(payload);
    auto full = LiberaGpuGeneratedDrawBinding{};
    full.structSize = sizeof(full);
    std::memcpy(full.nodeId, item->nodeId.data(), 16);
    std::memcpy(full.producer, item->producer.data(), 16);
    full.slot = item->slot;
    full.association = item->association;
    full.index = item->index;
    full.output = static_cast<std::uint32_t>(item->output);
    return copyOut(full, binding);
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_ancestor_producer(
    LiberaGpuPayloadHandle payload, uint32_t index, LiberaGpuAncestorProducer* producer)
{
    const auto* item = payload ? at(payload->payload.ancestorProducers, index) : nullptr;
    if (!item) return missing(payload);
    auto full = LiberaGpuAncestorProducer{};
    full.structSize = sizeof(full);
    std::memcpy(full.nodeId, item->nodeId.data(), 16);
    full.kind = static_cast<std::uint32_t>(item->kind);
    full.hasContainer = item->container ? 1u : 0u;
    if (item->container) std::memcpy(full.container, item->container->data(), 16);
    return copyOut(full, producer);
}

namespace interop_gpu_payload_detail {
// The text, or null: the package has no such place.
auto textOf(LiberaGpuPayloadHandle payload, std::uint32_t which, std::uint32_t owner, std::uint32_t index, std::uint32_t part) -> const std::string*
{
    const auto& scope = payload->payload;
    const std::string* text = nullptr;
    const auto* item = program(payload, owner);
    const auto tagOf = [&](const std::vector<std::string>& tags) { return at(tags, part); };
    switch (which)
    {
    case LIBERA_GPU_STRING_RENDER_VIEW: text = &scope.renderView; break;
    case LIBERA_GPU_STRING_PROGRAM_ID: text = item ? &item->programId : nullptr; break;
    case LIBERA_GPU_STRING_CONTENT_HASH: text = item ? &item->contentHash : nullptr; break;
    case LIBERA_GPU_STRING_KERNEL_ID: text = item && index < 2 ? &item->kernels[index].id : nullptr; break;
    case LIBERA_GPU_STRING_RESOURCE_ID:
    case LIBERA_GPU_STRING_RESOURCE_PATH:
    {
        const auto* resource = item ? at(item->resources, index) : nullptr;
        if (resource)
        {
            text = which == LIBERA_GPU_STRING_RESOURCE_ID ? &resource->id : &resource->path;
        }
        break;
    }
    case LIBERA_GPU_STRING_RENDERER_FLOW_ID:
    case LIBERA_GPU_STRING_RENDERER_MATERIAL:
    case LIBERA_GPU_STRING_RENDERER_TARGET_SLOT:
    case LIBERA_GPU_STRING_RENDERER_MODEL_ASSET:
    {
        static const std::string empty;
        const auto* binding = renderer(payload, owner, index);
        if (!binding) break;
        text = which == LIBERA_GPU_STRING_RENDERER_FLOW_ID ? &binding->flowId
            : which == LIBERA_GPU_STRING_RENDERER_MATERIAL ? &binding->material
            : which == LIBERA_GPU_STRING_RENDERER_TARGET_SLOT ? &binding->target.slot
            : binding->model ? &binding->model->assetPath : &empty;
        break;
    }
    case LIBERA_GPU_STRING_RENDERER_MATERIAL_PARAMETER:
    {
        const auto* binding = renderer(payload, owner, index);
        text = binding && part < binding->materialParameters.names.size() ? &binding->materialParameters.names[part] : nullptr;
        break;
    }
    case LIBERA_GPU_STRING_TOPOLOGY_MATERIAL:
    case LIBERA_GPU_STRING_TOPOLOGY_TARGET_SLOT:
    {
        const auto* draw = topology(payload, owner, index);
        if (draw) text = which == LIBERA_GPU_STRING_TOPOLOGY_MATERIAL ? &draw->material : &draw->target.slot;
        break;
    }
    case LIBERA_GPU_STRING_FIELD_SOURCE_TAG: text = item && item->fieldSource ? tagOf(item->fieldSource->tags) : nullptr; break;
    case LIBERA_GPU_STRING_FLUID2D_MATERIAL:
        text = at(scope.fluids2D, index) ? &scope.fluids2D[index].material : nullptr;
        break;
    case LIBERA_GPU_STRING_FLUID2D_TEXTURE:
        text = at(scope.fluids2D, index) ? &scope.fluids2D[index].texture : nullptr;
        break;
    case LIBERA_GPU_STRING_FLUID2D_FIELD_TAG:
        text = at(scope.fluids2D, index) ? tagOf(scope.fluids2D[index].field.tags) : nullptr;
        break;
    case LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG:
        text = at(scope.fluids3D, index) && scope.fluids3D[index].fieldSource ? tagOf(scope.fluids3D[index].fieldSource->tags) : nullptr;
        break;
    case LIBERA_GPU_STRING_FLUID3D_FIELD_TAG:
        text = at(scope.fluids3D, index) ? tagOf(scope.fluids3D[index].field.tags) : nullptr;
        break;
    case LIBERA_GPU_STRING_GENERATED_DRAW_NAME:
        text = at(scope.generatedDrawBindings, index) ? &scope.generatedDrawBindings[index].name : nullptr;
        break;
    case LIBERA_GPU_STRING_NODE_PACK:
    case LIBERA_GPU_STRING_NODE_PACK_EXPORTED:
    case LIBERA_GPU_STRING_NODE_PACK_RUNNING:
    {
        const auto* pack = item ? at(item->nodePacks, index) : nullptr;
        if (pack) text = which == LIBERA_GPU_STRING_NODE_PACK ? &pack->id : which == LIBERA_GPU_STRING_NODE_PACK_EXPORTED ? &pack->exported : &pack->running;
        break;
    }
    default: break;
    }
    return text;
}

struct Values final {
    const void* data = nullptr;
    std::size_t count = 0, element = 0; // element 0: the package has no such list
};

auto valuesOf(LiberaGpuPayloadHandle payload, std::uint32_t which, std::uint32_t owner, std::uint32_t index) -> Values
{
    const auto& scope = payload->payload;
    const auto* item = program(payload, owner);
    const auto bytes = [](const std::vector<std::uint8_t>& values) { return Values{values.data(), values.size(), 1}; };
    switch (which)
    {
    case LIBERA_GPU_VALUES_CONTAINERS:
        return Values{scope.containers.data(), scope.containers.size(), 16};
    case LIBERA_GPU_VALUES_PARENT_SCOPES:
        return Values{scope.parentScopes.data(), scope.parentScopes.size(), 16};
    case LIBERA_GPU_VALUES_KERNEL_PACKET:
        if (item && index < 2) return bytes(item->kernels[index].packet);
        break;
    case LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH:
    case LIBERA_GPU_VALUES_RENDERER_SPRITE_ANIMATION:
    {
        const auto* binding = renderer(payload, owner, index);
        if (!binding) break;
        if (which == LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH) return bytes(binding->renderGraph.packet);
        static const std::vector<double> none;
        const auto& values = binding->spriteAnimation ? binding->spriteAnimation->values : none;
        return Values{values.data(), values.size(), sizeof(double)};
    }
    case LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_PACKET:
    case LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_INPUTS:
    case LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH:
    {
        const auto* draw = topology(payload, owner, index);
        if (!draw) break;
        static const std::vector<std::uint8_t> nothing;
        if (which == LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_PACKET) return bytes(draw->custom ? draw->custom->packet : nothing);
        if (which == LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH) return bytes(draw->renderGraph ? draw->renderGraph->packet : nothing);
        const auto count = draw->custom ? draw->custom->inputs.size() * 4 : 0u;
        return Values{count ? draw->custom->inputs.data() : nullptr, count, sizeof(float)};
    }
    case LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES:
    {
        const auto* draw = topology(payload, owner, index);
        if (!draw) break;
        return Values{draw->pointValues.data(), draw->pointValues.size(), sizeof(std::uint32_t)};
    }
    default: break;
    }
    return {};
}
} // namespace interop_gpu_payload_detail

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_text(LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index,
    uint32_t part, const uint8_t** outText, uint64_t* outByteCount)
{
    if (outText) *outText = nullptr;
    if (outByteCount) *outByteCount = 0;
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto* text = outText && outByteCount ? textOf(payload, which, owner, index, part) : nullptr;
    if (!text) return LIBERA_INVALID_ARGUMENT;
    *outText = reinterpret_cast<const uint8_t*>(text->c_str());
    *outByteCount = text->size();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_list(LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner, uint32_t index,
    const void** outValues, uint64_t* outCount)
{
    if (outValues) *outValues = nullptr;
    if (outCount) *outCount = 0;
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto values = outValues && outCount ? valuesOf(payload, which, owner, index) : Values{};
    if (!values.element) return LIBERA_INVALID_ARGUMENT;
    if (values.count) *outValues = values.data;
    *outCount = values.count;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_string(LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner,
    uint32_t index, uint32_t part, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto* text = textOf(payload, which, owner, index, part);
    return text ? copyText(*text, destination, capacity, outByteCount) : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_values(LiberaGpuPayloadHandle payload, uint32_t which, uint32_t owner,
    uint32_t index, void* destination, uint64_t capacity, uint64_t* outCount)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    if (which == LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS)
    {
        const auto* binding = renderer(payload, owner, index);
        if (!binding) return LIBERA_INVALID_ARGUMENT;
        return liberafx::draw::detail::copyMaterialParameterBlocks(binding->materialParameters, destination, capacity, outCount);
    }
    const auto values = valuesOf(payload, which, owner, index);
    return values.element ? copyBytes(values.data, values.count, values.element, destination, capacity, outCount) : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_draw_levels_entry(
    LiberaGpuPayloadHandle payload, uint32_t owner, uint32_t kind, uint32_t index, int32_t* outEntry)
{
    if (!outEntry || kind > 1) return payload ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    if (kind == 0)
    {
        const auto* item = renderer(payload, owner, index);
        if (!item) return missing(payload);
        *outEntry = item->target.levels;
        return LIBERA_OK;
    }
    const auto* draw = topology(payload, owner, index);
    if (!draw) return missing(payload);
    *outEntry = draw->target.levels;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_set_project_operators(const uint8_t* block, uint64_t byteCount, char* message,
    uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if ((!block && byteCount) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto error = liberafx::draw::DescribeError{};
    try
    {
        const auto result = setProjectOperators(block, static_cast<std::size_t>(byteCount), &error);
        if (result != liberafx::Result::Ok) writeMessage(error.message, message, messageCapacity);
        return static_cast<LiberaResult>(result);
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_project_shaders_identity(const uint8_t* block, uint64_t byteCount, char* shipped,
    uint64_t shippedCapacity, char* table, uint64_t tableCapacity, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!block || byteCount > SIZE_MAX || !shipped || !table) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto error = liberafx::draw::DescribeError{};
        auto list = ProjectShaders{};
        const auto result = readProjectShaders(block, static_cast<std::size_t>(byteCount), list, &error);
        if (result != liberafx::Result::Ok) writeMessage(error.message, message, messageCapacity);
        else if (list.shipped.size() >= shippedCapacity || list.table.size() >= tableCapacity) return LIBERA_INSUFFICIENT_WORK;
        else
        {
            writeMessage(list.shipped, shipped, shippedCapacity);
            writeMessage(list.table, table, tableCapacity);
        }
        return static_cast<LiberaResult>(result);
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_node_pack_notice(LiberaGpuPayloadHandle payload, uint32_t program,
    uint32_t index, const char* effect, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto* item = interop_gpu_payload_detail::program(payload, program);
    const auto* pack = item ? at(item->nodePacks, index) : nullptr;
    if (!pack || !effect) return LIBERA_INVALID_ARGUMENT;
    try
    {
        return copyText(pack->changed ? nodePackNotice(*pack, effect) : std::string{}, destination, capacity, outByteCount);
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

const char* LIBERA_INTEROP_CALL libera_gpu_batch_fallback_name(uint32_t fallback)
{
    return fallback < static_cast<uint32_t>(liberafx::gpu_batch::Fallback::Count)
        ? liberafx::gpu_batch::fallbackName(static_cast<liberafx::gpu_batch::Fallback>(fallback)) : "unknown";
}

// ---- The GPU systems of a host and their frame (liberafx/GpuFrame.h) ----

// Defined with the CPU particle interop: a zero container and instance 0 select the root.
auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId, liberafx::SpawnableScope& out) -> bool;

struct LiberaGpuSystem final { std::shared_ptr<liberafx::gpu::GpuSystem> system; };
struct LiberaGpuFrames final { liberafx::gpu::GpuFrames frames; };

LiberaResult LIBERA_INTEROP_CALL libera_gpu_system_create(LiberaSpawnableHostHandle host, const LiberaGpuSystemInput* input,
    const char* effect, LiberaGpuSystemHandle* outSystem, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!outSystem) return LIBERA_INVALID_ARGUMENT;
    *outSystem = nullptr;
    auto scope = liberafx::SpawnableScope{};
    if (!input || input->structSize != sizeof(LiberaGpuSystemInput) || !input->payload || !input->payload->payload.package || input->reserved || input->kind > LIBERA_GPU_SYSTEM_FLUID3D ||
        !readCpuParticleScope(input->containerId, input->instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    const auto name = effect ? std::string_view(effect) : std::string_view{};
    const auto result = liberafx::interop_detail::guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto made = std::make_unique<LiberaGpuSystem>();
        made->system = liberafx::gpu::GpuSystem::create(input->payload->shared, static_cast<liberafx::gpu::GpuSystemKind>(input->kind), input->index, input->user);
        if (!made->system) return LIBERA_INVALID_ARGUMENT;
        auto why = std::string{};
        const auto result = liberafx::interop_detail::findSpawnableHost(host)->addGpuSystem(made->system, scope, name, &why);
        writeMessage(why, message, messageCapacity);
        if (result == liberafx::Result::Ok) *outSystem = made.release();
        return static_cast<LiberaResult>(result);
    });
    if (result == LIBERA_OUT_OF_MEMORY) writeMessage("The computer has no memory left for a GPU system.", message, messageCapacity);
    return result;
}

void LIBERA_INTEROP_CALL libera_gpu_system_release(LiberaGpuSystemHandle system) { delete system; }

struct LiberaEffectMemory final { liberafx::EffectMemoryShare share; };

LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_take(LiberaSpawnableHostHandle host, uint64_t bytes, uint64_t resource,
    const char* effect, LiberaEffectMemoryHandle* outShare, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!outShare) return LIBERA_INVALID_ARGUMENT;
    *outShare = nullptr;
    const auto result = liberafx::interop_detail::guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto made = std::make_unique<LiberaEffectMemory>();
        auto why = std::string{};
        made->share = liberafx::interop_detail::findSpawnableHost(host)->takeGraphicsMemory(bytes, resource, effect ? std::string_view(effect) : std::string_view{}, &why);
        writeMessage(why, message, messageCapacity);
        if (!made->share) return LIBERA_INSUFFICIENT_WORK;
        *outShare = made.release();
        return LIBERA_OK;
    });
    if (result == LIBERA_OUT_OF_MEMORY) writeMessage("The computer has no memory left for the sum of an effect.", message, messageCapacity);
    return result;
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_memory_take_fluid(LiberaSpawnableHostHandle host, LiberaGpuPayloadHandle payload,
    uint32_t kind, uint32_t index, const char* effect, LiberaEffectMemoryHandle* outShare, char* message, uint64_t messageCapacity)
{
    if (outShare) *outShare = nullptr;
    if (!payload) return LIBERA_INVALID_HANDLE;
    const auto& from = payload->payload;
    if (kind == LIBERA_GPU_SYSTEM_FLUID2D && index < from.fluids2D.size())
        return libera_effect_memory_take(host, liberafx::gpu::fluidBytes(from.fluids2D[index]), 0, effect, outShare, message, messageCapacity);
    if (kind == LIBERA_GPU_SYSTEM_FLUID3D && index < from.fluids3D.size())
        return libera_effect_memory_take(host, liberafx::gpu::fluidBytes(from.fluids3D[index]), 0, effect, outShare, message, messageCapacity);
    return LIBERA_INVALID_ARGUMENT;
}

void LIBERA_INTEROP_CALL libera_effect_memory_release(LiberaEffectMemoryHandle share) { delete share; }

LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_bytes(LiberaGpuPayloadHandle payload, uint64_t* outBytes)
{
    if (!payload) return LIBERA_INVALID_HANDLE;
    if (!outBytes) return LIBERA_INVALID_ARGUMENT;
    *outBytes = liberafx::gpu::scopeBytes(payload->payload);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_create(LiberaGpuFramesHandle* outFrames)
{
    if (!outFrames) return LIBERA_INVALID_ARGUMENT;
    *outFrames = new (std::nothrow) LiberaGpuFrames{};
    return *outFrames ? LIBERA_OK : LIBERA_OUT_OF_MEMORY;
}

void LIBERA_INTEROP_CALL libera_gpu_frames_release(LiberaGpuFramesHandle frames)
{
    if (frames && frames->frames.close()) delete frames;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_begin(LiberaGpuFramesHandle frames)
{
    if (!frames) return LIBERA_INVALID_HANDLE;
    try { return static_cast<LiberaResult>(frames->frames.begin()); }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_add_gpu_frame(LiberaSpawnableHostHandle host, LiberaGpuFramesHandle frames,
    const LiberaGpuFrameInput* input, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!frames) return LIBERA_INVALID_HANDLE;
    if (!input) return LIBERA_INVALID_ARGUMENT;
    return liberafx::interop_detail::guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto why = std::string{};
        const auto result = liberafx::interop_detail::findSpawnableHost(host)->fillGpuFrame(frames->frames, *input, &why);
        writeMessage(why, message, messageCapacity);
        return static_cast<LiberaResult>(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_end(LiberaGpuFramesHandle frames)
{
    return frames ? static_cast<LiberaResult>(frames->frames.end()) : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_take(LiberaGpuFramesHandle frames, const LiberaGpuFrame** outFrame)
{
    if (!outFrame) return LIBERA_INVALID_ARGUMENT;
    *outFrame = nullptr;
    if (!frames) return LIBERA_INVALID_HANDLE;
    *outFrame = frames->frames.take();
    return *outFrame ? LIBERA_OK : LIBERA_NOT_READY;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frames_give(LiberaGpuFramesHandle frames, const LiberaGpuFrame* frame, uint64_t number)
{
    if (!frames) return LIBERA_INVALID_HANDLE;
    auto last = false;
    const auto given = frames->frames.giveLast(frame, number, last);
    if (last) delete frames; // released before
    return given ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frame_view(const LiberaCoordinateBasis* basis, const double* effectOrigin,
    const LiberaGpuFrameCamera* camera, LiberaGpuFrameView* outView)
{
    if (!camera || !outView) return LIBERA_INVALID_ARGUMENT;
    const auto from = basis ? liberafx::CoordinateBasis{{basis->axisX, basis->axisY, basis->axisZ}, basis->unitsPerMetre} : liberafx::CoordinateBasis{};
    return liberafx::gpu::frameView(from, effectOrigin, camera, *outView) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_frame_depth(const LiberaCoordinateBasis* basis, const double* effectOrigin,
    const float* draw, const LiberaGpuFrameDepth* picture, float* outRows)
{
    if (!draw || !picture || !outRows) return LIBERA_INVALID_ARGUMENT;
    const auto from = basis ? liberafx::CoordinateBasis{{basis->axisX, basis->axisY, basis->axisZ}, basis->unitsPerMetre} : liberafx::CoordinateBasis{};
    return liberafx::gpu::frameDepth(from, effectOrigin, draw, *picture, outRows) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}
