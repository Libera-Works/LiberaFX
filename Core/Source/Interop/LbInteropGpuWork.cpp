// #574 the GPU work lists through the C ABI (liberafx/GpuWork.h).
#include "LbInteropMaterialParameters.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>
#include <unordered_map>

// The map lock guards the lookup of a handle only; a maker itself is used from one thread at a time.
namespace interop_gpu_work_detail {
namespace work = liberafx::gpu_work;

// The records of a list are the C++ ones.
#define LIBERA_SAME_FIELD(C, Cpp, field) (offsetof(C, field) == offsetof(Cpp, field))
static_assert(sizeof(LiberaGpuWorkResource) == sizeof(work::Resource) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, external) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, stride) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, count) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, module) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, slot) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, dataOffset) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, dataSize) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, clear) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, owner) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, kind));
static_assert(sizeof(LiberaGpuWorkDispatch) == sizeof(work::Dispatch) && LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, module) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, kernel) && LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, stage) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, step) && LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, bindings) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, constants) && LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, constantsSize) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, groups) && LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, indirect) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkDispatch, work::Dispatch, indirectOffset));
static_assert(sizeof(LiberaGpuWorkRepeat) == sizeof(work::Repeat) && LIBERA_SAME_FIELD(LiberaGpuWorkRepeat, work::Repeat, first) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkRepeat, work::Repeat, count) && LIBERA_SAME_FIELD(LiberaGpuWorkRepeat, work::Repeat, rounds) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkRepeat, work::Repeat, constantsStride));
static_assert(sizeof(LiberaGpuWorkReadback) == sizeof(work::Readback) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkReadback, work::Readback, after) && LIBERA_SAME_FIELD(LiberaGpuWorkReadback, work::Readback, resource) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkReadback, work::Readback, bytes) && LIBERA_SAME_FIELD(LiberaGpuWorkReadback, work::Readback, tag));
#undef LIBERA_SAME_FIELD
static_assert(LIBERA_GPU_WORK_UNBOUND == work::kLbUnbound);
static_assert(LIBERA_GPU_WORK_MODULE_PARTICLE_SORT == static_cast<int>(work::Module::ParticleSort) &&
    LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS == static_cast<int>(work::Module::InstanceParameters) &&
    LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES == static_cast<int>(work::Module::SpriteInstances) &&
    LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES == static_cast<int>(work::Module::ModelInstances) &&
    LIBERA_GPU_WORK_MODULE_RENDER_GRAPH == static_cast<int>(work::Module::RenderGraph) &&
    LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH == static_cast<int>(work::Module::RenderGraphBatch) &&
    LIBERA_GPU_WORK_MODULE_DRAW_BOX == static_cast<int>(work::Module::DrawBox) &&
    LIBERA_GPU_WORK_MODULE_STRIP_BOX == static_cast<int>(work::Module::StripBox) &&
    LIBERA_GPU_WORK_MODULE_METABALL == static_cast<int>(work::Module::Metaball) &&
    LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND == static_cast<int>(work::Module::ParticleBlend) &&
    LIBERA_GPU_WORK_MODULE_REACH == static_cast<int>(work::Module::Reach));

std::mutex& makersMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<LiberaGpuWorkHandle, std::unique_ptr<work::Builder>>& makers()
{
    static std::unordered_map<LiberaGpuWorkHandle, std::unique_ptr<work::Builder>> map;
    return map;
}

LiberaGpuWorkHandle nextMaker = 0;

work::Builder* find(LiberaGpuWorkHandle handle)
{
    const std::lock_guard lock(makersMutex());
    const auto found = makers().find(handle);
    return found == makers().end() ? nullptr : found->second.get();
}

void addGraph(work::Builder& builder, LiberaGpuWorkGraph& graph)
{
    auto input = work::RenderGraphInput{};
    input.count = graph.count;
    input.particleBase = graph.particleBase;
    input.particleLayout = graph.particleLayout;
    input.outputStride = graph.outputStride;
    input.positionSlot = graph.positionSlot;
    input.qualityTier = graph.qualityTier;
    input.registers = graph.registers;
    input.time = graph.time;
    input.sizeScale = graph.sizeScale;
    input.finishTime = graph.finishTime;
    input.finishProgress = graph.finishProgress;
    std::copy(graph.view, graph.view + 16, input.view);
    std::copy(graph.draw, graph.draw + 16, input.draw);
    std::copy(graph.projection, graph.projection + 4, input.projection);
    builder.owner = graph.owner;
    graph.rows = work::addRenderGraph(builder, input, {graph.particles, graph.program, graph.customData, graph.segments, graph.segmentOf});
}

// The rows that a record reads: an external buffer, or what a graph of the same call writes.
auto rowsOf(const LiberaGpuWorkInputs& inputs, std::uint32_t outputs) -> std::uint32_t
{
    return (outputs & LIBERA_GPU_WORK_ROWS_OF) == 0 ? outputs : work::inList(inputs.graphs[outputs & ~LIBERA_GPU_WORK_ROWS_OF].rows);
}

void addSort(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkSort& sort)
{
    auto input = work::SortInput{};
    input.count = sort.count;
    input.particleBase = sort.particleBase;
    input.particleLayout = sort.particleLayout;
    input.outputStride = sort.outputStride;
    input.positionSlot = sort.positionSlot;
    input.mode = sort.mode;
    input.method = sort.method;
    input.resolution = sort.resolution;
    input.hasBox = sort.hasBox;
    std::copy(sort.view, sort.view + 16, input.view);
    std::copy(sort.boxCentre, sort.boxCentre + 3, input.boxCenter);
    std::copy(sort.boxExtent, sort.boxExtent + 3, input.boxExtent);
    input.plan = sort.plan;
    builder.owner = sort.owner;
    sort.order = work::addParticleSort(builder, input, sort.particles, rowsOf(inputs, sort.outputs));
}

// The order of the sort that a draw names, or kLbUnbound.
auto orderOf(const LiberaGpuWorkInputs& inputs, std::uint32_t sort) -> std::uint32_t
{
    return sort == LIBERA_GPU_WORK_UNBOUND ? work::kLbUnbound : work::inList(inputs.sorts[sort].order);
}

void addInstances(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkInstances& item)
{
    auto input = work::InstancesInput{};
    auto buffers = work::InstanceBuffers{};
    buffers.particles = item.particles;
    buffers.outputs = rowsOf(inputs, item.outputs);
    buffers.order = orderOf(inputs, item.sort);
    buffers.instances = item.instances;
    buffers.timeline = item.timeline;
    input.count = item.count;
    input.particleBase = item.particleBase;
    input.particleLayout = item.particleLayout;
    input.outputStride = item.outputStride;
    input.sorted = buffers.order != work::kLbUnbound ? 1u : 0u;
    input.position = item.position;
    input.right = item.right;
    input.up = item.up;
    input.color = item.color;
    input.size = item.size;
    input.zAxis = item.zAxis;
    input.scale = item.scale;
    input.parts = item.parts;
    input.cpuSprite = item.cpuSprite;
    input.frameBlend = item.frameBlend;
    input.animation = item.animation;
    static_assert(sizeof input.rows == sizeof item.rows);
    std::memcpy(input.rows, item.rows, sizeof input.rows);
    const auto groups = work::IndirectGroups{item.groups, item.groupsOffset};
    builder.owner = item.owner;
    auto made = work::SpriteResources{};
    if (item.model != 0) work::addModelInstances(builder, input, buffers, groups);
    else made = work::addSpriteInstances(builder, input, buffers, groups);
    item.channels = made.channels;
    item.drawnSlots = made.drawnSlots;
}

bool addParameters(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkParameters& item)
{
    auto copies = liberafx::interop_detail::MaterialParameterCopies{};
    auto pass = liberafx::draw::MaterialParameterPass{};
    if (!liberafx::interop_detail::readMaterialParameterPass(&item.pass, item.blocks, item.blockCount, copies, pass)) return false;
    const auto order = orderOf(inputs, item.sort);
    pass.ordered = order != work::kLbUnbound;
    builder.owner = item.owner;
    item.channels = work::addInstanceParameters(builder, pass, rowsOf(inputs, item.outputs), order, {item.groups, item.groupsOffset});
    return item.channels != work::kLbUnbound;
}

void addBlend(work::Builder& builder, const LiberaGpuWorkBlend& item)
{
    auto input = work::ParticleBlendInput{};
    input.capacity = item.capacity;
    input.particleBase = item.particleBase;
    input.alpha = item.alpha;
    builder.owner = item.owner;
    work::addParticleBlend(builder, input, item.particles, item.previous, item.drawn);
}

void addMetaballs(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkMetaballs& item)
{
    auto input = work::MetaballInput{};
    input.count = item.count;
    input.particleBase = item.particleBase;
    input.outputStride = item.outputStride;
    input.positionSlot = item.position;
    input.rightSlot = item.right;
    input.upSlot = item.up;
    input.colorSlot = item.color;
    input.maxGridResolution = item.maxGridResolution;
    input.maxVertices = item.maxVertices;
    input.isoLevel = item.isoLevel;
    input.voxelSize = item.voxelSize;
    static_assert(sizeof input.rows == sizeof item.rows);
    std::memcpy(input.rows, item.rows, sizeof input.rows);
    builder.owner = item.owner;
    const auto made = work::addMetaballs(builder, input, {item.particles, rowsOf(inputs, item.outputs), item.triangleTable});
    item.vertices = made.vertices;
    item.drawArgs = made.drawArgs;
}

void addBox(work::Builder& builder, LiberaGpuWorkBox& item)
{
    builder.owner = item.owner;
    if (item.instances == LIBERA_GPU_WORK_UNBOUND)
    {
        auto input = work::StripBoxInput{};
        input.segments = item.count;
        input.halfWidth = item.halfWidth;
        static_assert(sizeof input.toBox == sizeof item.toBox);
        std::memcpy(input.toBox, item.toBox, sizeof input.toBox);
        item.words = work::addStripBox(builder, input, {item.points, item.segments, item.counters});
        return;
    }
    auto input = work::DrawBoxInput{};
    input.instances = item.count;
    std::copy_n(item.meshCentre, 3, input.meshCentre);
    std::copy_n(item.meshExtent, 3, input.meshExtent);
    std::memcpy(input.toBox, item.toBox, sizeof input.toBox);
    item.words = work::addDrawBox(builder, input, item.instances);
}

void addReach(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkReach& item)
{
    auto input = work::ReachInput{};
    input.instances = item.count;
    input.particles = item.particles;
    input.outputStride = item.outputStride;
    input.offsetSlot = item.offsetSlot;
    input.unitsPerMetre = item.unitsPerMetre;
    std::copy_n(item.boxMin, 3, input.boxMin);
    std::copy_n(item.boxMax, 3, input.boxMax);
    std::copy_n(item.meshCentre, 3, input.meshCentre);
    std::copy_n(item.meshExtent, 3, input.meshExtent);
    builder.owner = item.owner;
    item.words = work::addReach(builder, input, item.instances,
        item.outputs == LIBERA_GPU_WORK_UNBOUND ? work::kLbUnbound : rowsOf(inputs, item.outputs));
}

// A list of records of the right size.
template <typename Item>
bool sized(const Item* items, std::uint32_t count)
{
    if (count != 0 && !items) return false;
    for (auto index = 0u; index < count; ++index)
        if (items[index].structSize != sizeof(Item)) return false;
    return true;
}

// The same, and each names a sort that is there.
template <typename Item>
bool readable(const LiberaGpuWorkInputs& inputs, const Item* items, std::uint32_t count)
{
    if (!sized(items, count)) return false;
    for (auto index = 0u; index < count; ++index)
        if (items[index].sort != LIBERA_GPU_WORK_UNBOUND && items[index].sort >= inputs.sortCount) return false;
    return true;
}

// Every record that reads the rows of a graph names one that is there and wrote them.
template <typename Item>
bool rowsKnown(const LiberaGpuWorkInputs& inputs, const Item* items, std::uint32_t count, bool made)
{
    for (auto index = 0u; index < count; ++index)
    {
        const auto outputs = items[index].outputs;
        if (std::is_same_v<Item, LiberaGpuWorkReach> && outputs == LIBERA_GPU_WORK_UNBOUND) continue; // it does without
        if ((outputs & LIBERA_GPU_WORK_ROWS_OF) == 0) continue;
        const auto graph = outputs & ~LIBERA_GPU_WORK_ROWS_OF;
        if (graph >= inputs.graphCount || (made && inputs.graphs[graph].rows == work::kLbUnbound)) return false;
    }
    return true;
}

bool rowsKnown(const LiberaGpuWorkInputs& inputs, bool made)
{
    return rowsKnown(inputs, inputs.sorts, inputs.sortCount, made) && rowsKnown(inputs, inputs.instances, inputs.instancesCount, made) &&
        rowsKnown(inputs, inputs.parameters, inputs.parametersCount, made) && rowsKnown(inputs, inputs.metaballs, inputs.metaballsCount, made) &&
        rowsKnown(inputs, inputs.reaches, inputs.reachCount, made);
}

} // namespace interop_gpu_work_detail
using namespace interop_gpu_work_detail;

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_create(LiberaGpuWorkHandle* outWork)
{
    if (!outWork) return LIBERA_INVALID_ARGUMENT;
    *outWork = 0;
    try
    {
        auto maker = std::make_unique<work::Builder>();
        const std::lock_guard lock(makersMutex());
        const auto handle = ++nextMaker;
        makers().emplace(handle, std::move(maker));
        *outWork = handle;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_release(LiberaGpuWorkHandle handle)
{
    const std::lock_guard lock(makersMutex());
    return makers().erase(handle) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_make(LiberaGpuWorkHandle handle, const LiberaGpuWorkInputs* inputs, LiberaGpuWorkList* outList)
{
    if (!outList || outList->structSize != sizeof(LiberaGpuWorkList)) return LIBERA_INVALID_ARGUMENT;
    *outList = {};
    outList->structSize = sizeof(LiberaGpuWorkList);
    if (!inputs || inputs->structSize != sizeof(LiberaGpuWorkInputs)) return LIBERA_INVALID_ARGUMENT;
    if (!sized(inputs->sorts, inputs->sortCount) || !sized(inputs->graphs, inputs->graphCount) || !sized(inputs->blends, inputs->blendCount) ||
        !sized(inputs->metaballs, inputs->metaballsCount) || !sized(inputs->boxes, inputs->boxCount) || !sized(inputs->reaches, inputs->reachCount))
        return LIBERA_INVALID_ARGUMENT;
    if (!readable(*inputs, inputs->instances, inputs->instancesCount) || !readable(*inputs, inputs->parameters, inputs->parametersCount))
        return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < inputs->graphCount; ++index)
    {
        const auto& graph = inputs->graphs[index];
        if (graph.registers == 0 || graph.outputStride == 0 ||
            (graph.segments == LIBERA_GPU_WORK_UNBOUND) != (graph.segmentOf == LIBERA_GPU_WORK_UNBOUND)) return LIBERA_INVALID_ARGUMENT;
    }
    for (auto index = 0u; index < inputs->metaballsCount; ++index)
        if (inputs->metaballs[index].maxVertices == 0) return LIBERA_INVALID_ARGUMENT;
    if (!rowsKnown(*inputs, false)) return LIBERA_INVALID_ARGUMENT;
    auto* builder = find(handle);
    if (!builder) return LIBERA_INVALID_HANDLE;
    builder->reset();
    try
    {
        for (auto index = 0u; index < inputs->blendCount; ++index) addBlend(*builder, inputs->blends[index]);
        for (auto index = 0u; index < inputs->graphCount; ++index) addGraph(*builder, inputs->graphs[index]);
        if (!rowsKnown(*inputs, true)) return LIBERA_INVALID_ARGUMENT;
        for (auto index = 0u; index < inputs->sortCount; ++index) addSort(*builder, *inputs, inputs->sorts[index]);
        for (auto index = 0u; index < inputs->instancesCount; ++index) addInstances(*builder, *inputs, inputs->instances[index]);
        for (auto index = 0u; index < inputs->parametersCount; ++index)
            if (!addParameters(*builder, *inputs, inputs->parameters[index])) return LIBERA_INVALID_ARGUMENT;
        for (auto index = 0u; index < inputs->metaballsCount; ++index) addMetaballs(*builder, *inputs, inputs->metaballs[index]);
        for (auto index = 0u; index < inputs->boxCount; ++index) addBox(*builder, inputs->boxes[index]);
        for (auto index = 0u; index < inputs->reachCount; ++index) addReach(*builder, *inputs, inputs->reaches[index]);
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
    const auto list = builder->view();
    outList->resourceCount = list.resourceCount;
    outList->bindingCount = list.bindingCount;
    outList->dispatchCount = list.dispatchCount;
    outList->dataSize = list.dataSize;
    outList->resources = reinterpret_cast<const LiberaGpuWorkResource*>(list.resources);
    outList->bindings = list.bindings;
    outList->dispatches = reinterpret_cast<const LiberaGpuWorkDispatch*>(list.dispatches);
    outList->data = list.data;
    outList->repeatCount = list.repeatCount;
    outList->readbackCount = list.readbackCount;
    outList->repeats = reinterpret_cast<const LiberaGpuWorkRepeat*>(list.repeats);
    outList->readbacks = reinterpret_cast<const LiberaGpuWorkReadback*>(list.readbacks);
    return LIBERA_OK;
}
