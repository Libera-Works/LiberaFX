// #574 the GPU work lists through the C ABI (liberafx/GpuWork.h).
#include "LbInteropFluidSettings.h"
#include "LbInteropGpuWorkPlaces.h"
#include "LbInteropGpuWorkSettings.h"
#include "LbInteropMaterialParameters.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbFluidBudget.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <vector>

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
    LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, kind) && LIBERA_SAME_FIELD(LiberaGpuWorkResource, work::Resource, number));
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
static_assert(sizeof(LiberaGpuWorkLinks) == sizeof(work::ConstraintGather) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, points) && LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, segments) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, counters) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, segmentCapacity) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, pointCapacity) && LIBERA_SAME_FIELD(LiberaGpuWorkLinks, work::ConstraintGather, kind));
static_assert(sizeof(LiberaGpuWorkStepBuffers) == sizeof(work::ParticleStepBuffers) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, particles) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, registers) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, worldFields) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, spawnProgram) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, updateProgram) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, sceneDepth) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, events) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, spawnState) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepBuffers, work::ParticleStepBuffers, fieldMappings));
static_assert(sizeof(LiberaGpuWorkStepValues) == sizeof(work::ParticleStepInput) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, capacity) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, particleBase) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, worldFieldWords) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, qualityTier) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, spawnStart) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, spawnCount) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, spawnTotal) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, emitterSeed) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, eventSpawn) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, takeEvents) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, clearEvents) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, spawnPerSlot) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, remembers) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, deltaTime) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, time) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, emitterPosition) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, emitterRows) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkStepValues, work::ParticleStepInput, fieldMappings));
static_assert(sizeof(LiberaGpuWorkPooled) == sizeof(work::PooledWork) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, owner) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, kind) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, chunk) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, slot) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, slots) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, registerWords) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, particleLayout) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, alpha) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, previous) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, drawn) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, buffers) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, shows) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkPooled, work::PooledWork, step));
static_assert(LIBERA_GPU_WORK_POOLED_COPY == static_cast<int>(work::PooledKind::Copy) && LIBERA_GPU_WORK_POOLED_BLEND == static_cast<int>(work::PooledKind::Blend));
static_assert(sizeof(LiberaGpuWorkFluid3DState) == sizeof(work::Fluid3DWork) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, started) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, steppedFrames) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, sprayed) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, filled) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, time) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, discarded) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, owed) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DState, work::Fluid3DWork, ticket));
static_assert(sizeof(LiberaGpuWorkFluid3DSpray) == sizeof(work::Fluid3DSpray) &&
    offsetof(LiberaGpuWorkFluid3DSpray, set) == offsetof(work::Fluid3DSpray, events) + offsetof(liberafx::gpu::Fluid3DEvents, set) &&
    offsetof(LiberaGpuWorkFluid3DSpray, amount) == offsetof(work::Fluid3DSpray, events) + offsetof(liberafx::gpu::Fluid3DEvents, amount) &&
    offsetof(LiberaGpuWorkFluid3DSpray, fromSpeed) == offsetof(work::Fluid3DSpray, events) + offsetof(liberafx::gpu::Fluid3DEvents, fromSpeed) &&
    offsetof(LiberaGpuWorkFluid3DSpray, foam) == offsetof(work::Fluid3DSpray, events) + offsetof(liberafx::gpu::Fluid3DEvents, foam) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid3DSpray, work::Fluid3DSpray, records));
static_assert(sizeof(LiberaGpuWorkFluid2DState) == sizeof(work::Fluid2DWork) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, started) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, served) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, time) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, discarded) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, owed) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, ticket) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, partly) &&
    LIBERA_SAME_FIELD(LiberaGpuWorkFluid2DState, work::Fluid2DWork, waited));
#undef LIBERA_SAME_FIELD
static_assert(LIBERA_GPU_WORK_MODULE_FLUID3D == static_cast<int>(work::Module::Fluid3D) &&
    LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS == static_cast<int>(work::Module::Fluid3DSurfaceEvents) &&
    LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE == static_cast<int>(work::Module::Fluid3DVolumeTexture) &&
    LIBERA_GPU_WORK_MODULE_FLUID2D == static_cast<int>(work::Module::Fluid2D) &&
    LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT == static_cast<int>(work::Module::Fluid3DLight) &&
    LIBERA_GPU_WORK_MODULE_PROCEDURAL == static_cast<int>(work::Module::Procedural) &&
    LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT_POINTS == static_cast<int>(work::Module::Fluid3DLightPoints));
static_assert(LIBERA_GPU_WORK_UNBOUND == work::kLbUnbound);
static_assert(LIBERA_GPU_WORK_MODULE_PARTICLE_SORT == static_cast<int>(work::Module::ParticleSort) &&
    LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS == static_cast<int>(work::Module::InstanceParameters) &&
    LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES == static_cast<int>(work::Module::SpriteInstances) &&
    LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES == static_cast<int>(work::Module::ModelInstances) &&
    LIBERA_GPU_WORK_MODULE_RENDER_GRAPH == static_cast<int>(work::Module::RenderGraph) &&
    LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH == static_cast<int>(work::Module::RenderGraphBatch) &&
    LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES == static_cast<int>(work::Module::PointSetParticles) &&
    LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY == static_cast<int>(work::Module::PointSetTopology) &&
    LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL == static_cast<int>(work::Module::PointSetInstall) &&
    LIBERA_GPU_WORK_MODULE_CONSTRAINT == static_cast<int>(work::Module::Constraint) &&
    LIBERA_GPU_WORK_MODULE_FIELD_REDUCE == static_cast<int>(work::Module::FieldReduce) &&
    LIBERA_GPU_WORK_MODULE_FIELD_GATHER == static_cast<int>(work::Module::FieldGather) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY == static_cast<int>(work::Module::Topology) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM == static_cast<int>(work::Module::TopologyCustom) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_JOINED == static_cast<int>(work::Module::TopologyJoined) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE == static_cast<int>(work::Module::TopologyInterpolate) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER == static_cast<int>(work::Module::TopologyRender) &&
    LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE == static_cast<int>(work::Module::TopologySurface) &&
    LIBERA_GPU_WORK_MODULE_DRAW_BOX == static_cast<int>(work::Module::DrawBox) &&
    LIBERA_GPU_WORK_MODULE_STRIP_BOX == static_cast<int>(work::Module::StripBox) &&
    LIBERA_GPU_WORK_MODULE_METABALL == static_cast<int>(work::Module::Metaball) &&
    LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND == static_cast<int>(work::Module::ParticleBlend) &&
    LIBERA_GPU_WORK_MODULE_REACH == static_cast<int>(work::Module::Reach) &&
    LIBERA_GPU_WORK_MODULE_MIRRORED_MODELS == static_cast<int>(work::Module::MirroredModels) &&
    LIBERA_GPU_WORK_MODULE_PARTICLES == static_cast<int>(work::Module::Particles) &&
    LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS == static_cast<int>(work::Module::FakeLightRows) &&
    LIBERA_GPU_WORK_LIGHT_COUNT_WORDS == work::kLbLightCountWords);

std::mutex& makersMutex()
{
    static std::mutex mutex;
    return mutex;
}

struct Maker {
    work::Builder builder;
    work::PooledSteps pooled;
    std::vector<work::LightRowsCard> lightCards; // of one item of the lights; keeps its memory from frame to frame
};

std::unordered_map<LiberaGpuWorkHandle, std::unique_ptr<Maker>>& makers()
{
    static std::unordered_map<LiberaGpuWorkHandle, std::unique_ptr<Maker>> map;
    return map;
}

LiberaGpuWorkHandle nextMaker = 0;

Maker* find(LiberaGpuWorkHandle handle)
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
    std::copy_n(graph.clock, 5, input.clock);
    std::copy(graph.view, graph.view + 16, input.view);
    std::copy(graph.draw, graph.draw + 16, input.draw);
    std::copy(graph.projection, graph.projection + 4, input.projection);
    builder.owner = graph.owner;
    graph.rows = work::addRenderGraph(builder, input, {graph.particles, graph.program, graph.segments, graph.segmentOf});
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
    input.particleLayout = item.particleLayout;
    input.alpha = item.alpha;
    builder.owner = item.owner;
    work::addParticleBlend(builder, input, item.particles, item.previous, item.drawn);
}

void addMetaballs(work::Builder& builder, const LiberaGpuWorkInputs& inputs, LiberaGpuWorkMetaballs& item)
{
    auto input = work::MetaballInput{};
    input.count = item.count;
    input.particleBase = item.particleBase;
    input.particleLayout = item.particleLayout;
    input.outputStride = item.outputStride;
    input.positionSlot = item.position;
    input.rightSlot = item.right;
    input.upSlot = item.up;
    input.colorSlot = item.color;
    input.shapeSlot = item.shape;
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

void addMirrored(work::Builder& builder, LiberaGpuWorkMirrored& item)
{
    auto input = work::MirroredModelsInput{};
    input.instances = item.count;
    input.split = item.mirrored != LIBERA_GPU_WORK_UNBOUND ? 1u : 0u;
    input.firstRow = item.firstRow;
    input.turn = item.turn;
    builder.owner = item.owner;
    item.seen = work::addMirroredModels(builder, input, item.instances, item.mirrored);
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

void addPointSet(work::Builder& builder, const LiberaGpuWorkPointSet& item)
{
    builder.owner = item.owner;
    if (item.source)
    {
        auto& source = *item.source->source;
        if (item.particles != LIBERA_GPU_WORK_UNBOUND)
            source.addPointSet(builder, work::PointSetParticlesBuffers{item.particles, item.region, item.scratch}, item.particleLayout, item.last != 0);
        else
            source.addPointSet(builder, work::PointSetTopologyBuffers{item.points, item.segments, item.counters, item.region, item.scratch}, item.last != 0);
        return;
    }
    if (item.particles != LIBERA_GPU_WORK_UNBOUND)
    {
        auto input = work::PointSetParticlesInput{};
        input.slots = item.slots;
        input.points = item.pointCapacity;
        input.events = item.events;
        input.particleLayout = item.particleLayout;
        work::addPointSetParticles(builder, input, {item.particles, item.region, item.scratch});
        return;
    }
    auto input = work::PointSetTopologyInput{};
    input.slots = item.slots;
    input.points = item.pointCapacity;
    input.primitives = item.primitiveCapacity;
    work::addPointSetTopology(builder, input, {item.points, item.segments, item.counters, item.region, item.scratch});
}

void addConstraint(work::Builder& builder, const LiberaGpuWorkConstraint& item)
{
    const auto settings = constraintSettings(item);
    auto step = work::ConstraintStep{};
    step.capacity = item.capacity;
    step.particleLayout = item.particleLayout;
    step.spawnTotal = item.spawnTotal;
    step.spawnCount = item.spawnCount;
    step.constraint = item.constraint;
    step.breakEvents = breakEvents(item);
    step.deltaTime = item.deltaTime;
    const auto buffers = work::ConstraintBuffers{item.particles, item.positions, item.links, item.noPoints, item.noWords,
        item.events, item.shapes};
    builder.owner = item.owner;
    if (item.pass == LIBERA_GPU_WORK_CONSTRAINT_BEGIN) work::addConstraintBegin(builder, settings, step, buffers);
    else if (item.pass == LIBERA_GPU_WORK_CONSTRAINT_SOLVE) work::addConstraintSolve(builder, settings, step, buffers);
    else // the records are the C++ ones, so nothing is copied and a frame allocates nothing (#388)
        work::addConstraintLinks(builder, settings, step, buffers, reinterpret_cast<const work::ConstraintGather*>(item.topologies), item.topologyCount);
}

void addGather(work::Builder& builder, LiberaGpuWorkFieldGather& item)
{
    builder.owner = item.owner;
    item.cells = LIBERA_GPU_WORK_UNBOUND;
    if (item.source) return item.source->source->addGrid(builder, item.particles, item.count, item.particleLayout);
    auto input = work::FieldGatherInput{};
    input.particles = item.count;
    input.words = item.dims[0] * item.dims[1] * item.dims[2] * 4;
    input.channel = item.channel;
    input.particleLayout = item.particleLayout;
    input.customOffset = item.customOffset;
    input.customWidth = item.customWidth;
    std::copy_n(item.dims, 3, input.dims);
    input.cell = item.cell;
    static_assert(sizeof input.gridRows == sizeof item.gridRows);
    std::memcpy(input.gridRows, item.gridRows, sizeof input.gridRows);
    item.cells = work::addFieldGather(builder, input, item.particles);
}

void addTopology(work::Builder& builder, const LiberaGpuWorkTopology& item)
{
    auto buffers = work::TopologyBuffers{};
    buffers.particles = item.particles;
    buffers.drawn = item.drawn;
    buffers.pointRows = item.pointRows;
    buffers.history = item.history;
    buffers.meta = item.meta;
    buffers.points = item.points;
    buffers.segments = item.segments;
    buffers.counters = item.counters;
    buffers.drawnPoints = item.drawnPoints;
    buffers.drawnSegments = item.drawnSegments;
    buffers.drawnCounters = item.drawnCounters;
    buffers.starts = item.starts;
    buffers.ranks = item.ranks;
    buffers.outputs = item.outputs;
    builder.owner = item.owner;
    work::addTopology(builder, topologyInput(item), buffers);
}

void addTopologyFrame(work::Builder& builder, const LiberaGpuWorkTopologyFrame& item)
{
    builder.owner = item.owner;
    work::addTopologyFrame(builder, *item.frame,
        {item.particles, item.particles, item.pointRows, item.history, item.meta, item.points, item.segments, item.counters});
}

void addTopologyRender(work::Builder& builder, const LiberaGpuWorkTopologyRender& item)
{
    auto input = work::TopologyRenderInput{};
    input.pointCapacity = item.pointCapacity;
    input.outputStride = item.outputStride;
    input.qualityTier = item.qualityTier;
    input.curvePieces = item.curvePieces;
    input.valueRows = item.valueRows;
    input.program = item.program;
    input.registers = item.registers;
    input.time = item.time;
    input.finishTime = item.finishTime;
    input.finishProgress = item.finishProgress;
    std::copy_n(item.clock, 5, input.clock);
    static_assert(sizeof input.view == sizeof item.view);
    std::memcpy(input.view, item.view, sizeof input.view);
    std::copy_n(item.projection, 4, input.projection);
    builder.owner = item.owner;
    work::addTopologyRender(builder, input, item.points, item.counters);
}

void addTopologySurface(work::Builder& builder, LiberaGpuWorkTopologySurface& item)
{
    auto input = work::TopologySurfaceInput{};
    input.facing = item.facing;
    input.crossRibbon = item.crossRibbon;
    input.curvePieces = item.curvePieces;
    input.segmentCapacity = item.segmentCapacity;
    input.maxVertices = item.maxVertices;
    input.widthToHost = item.widthToHost;
    static_assert(sizeof input.simToHost == sizeof item.simToHost);
    std::memcpy(input.simToHost, item.simToHost, sizeof input.simToHost);
    std::copy_n(item.camera, 4, input.camera);
    std::copy_n(item.up, 3, input.up);
    builder.owner = item.owner;
    const auto made = work::addTopologySurface(builder, input, item.points, item.segments, item.counters);
    item.vertices = made.vertices;
    item.drawArgs = made.drawArgs;
}

bool topologyFrameReadable(const LiberaGpuWorkTopologyFrame& item)
{
    if (!item.frame || item.frame->structSize < sizeof *item.frame || item.frame->version != LIBERA_TOPOLOGY_COMPUTE_VERSION ||
        !layoutKnown(item.frame->constants.particleLayout) || (item.frame->dispatchCount != 0 && !item.frame->dispatches)) return false;
    for (auto index = 0u; index < item.frame->dispatchCount; ++index)
        if (item.frame->dispatches[index].kernel > LIBERA_TOPOLOGY_KERNEL_BUILD) return false;
    return true;
}

// The records are the C++ ones (above), so nothing is copied and a frame allocates nothing (#388).
void addParticles(work::Builder& builder, work::PooledSteps& pooled, const LiberaGpuWorkInputs& inputs)
{
    for (auto index = 0u; index < inputs.eventsClearCount; ++index)
    {
        const auto& item = inputs.eventsClears[index];
        builder.owner = item.owner;
        work::addEventsClear(builder, item.events, item.copies);
    }
    for (auto index = 0u; index < inputs.stepCount; ++index)
    {
        const auto& item = inputs.steps[index];
        builder.owner = item.owner;
        work::addParticleStep(builder, reinterpret_cast<const work::ParticleStepInput&>(item.values),
            reinterpret_cast<const work::ParticleStepBuffers&>(item.buffers), static_cast<work::ParticleStepPart>(item.part));
    }
    pooled.add(builder, reinterpret_cast<const work::PooledWork*>(inputs.pooled), inputs.pooledCount);
}

// What belongs to a step of the particles.
void addStep(work::Builder& builder, work::PooledSteps& pooled, const LiberaGpuWorkInputs& inputs)
{
    for (auto index = 0u; index < inputs.pointSetCount; ++index) addPointSet(builder, inputs.pointSets[index]);
    for (auto index = 0u; index < inputs.installCount; ++index)
    {
        const auto& item = inputs.installs[index];
        builder.owner = item.owner;
        work::addPointSetInstall(builder, item.set, item.regionWords, item.region, item.worldFields);
    }
    addParticles(builder, pooled, inputs);
    for (auto index = 0u; index < inputs.topologyCount; ++index) addTopology(builder, inputs.topologies[index]);
    for (auto index = 0u; index < inputs.topologyFrameCount; ++index) addTopologyFrame(builder, inputs.topologyFrames[index]);
    for (auto index = 0u; index < inputs.topologyRenderCount; ++index) addTopologyRender(builder, inputs.topologyRenders[index]);
    for (auto index = 0u; index < inputs.constraintCount; ++index) addConstraint(builder, inputs.constraints[index]);
    for (auto index = 0u; index < inputs.reduceCount; ++index)
    {
        const auto& item = inputs.reduces[index];
        builder.owner = item.owner;
        if (item.source)
        {
            item.source->source->addPoints(builder, item.particles, item.count, item.particleLayout);
            continue;
        }
        auto input = work::FieldReduceInput{};
        input.capacity = item.count;
        input.slots = item.slots;
        input.cell = item.cell;
        input.particleLayout = item.particleLayout;
        work::addFieldReduce(builder, input, item.particles, item.cells);
    }
    for (auto index = 0u; index < inputs.gatherCount; ++index) addGather(builder, inputs.gathers[index]);
}

template <typename Item, typename = void>
struct HasParticleLayout : std::false_type {};
template <typename Item>
struct HasParticleLayout<Item, std::void_t<decltype(Item::particleLayout)>> : std::true_type {};

// A list of records of the right size, whose particles have a layout that is known.
template <typename Item>
bool sized(const Item* items, std::uint32_t count)
{
    if (count != 0 && !items) return false;
    for (auto index = 0u; index < count; ++index)
    {
        if (items[index].structSize != sizeof(Item)) return false;
        if constexpr (std::is_same_v<Item, LiberaGpuWorkPointSet>)
        {
            if (items[index].particles != LIBERA_GPU_WORK_UNBOUND && liberafx::gpu_point_set::eventKinds(items[index].events) == 0 &&
                !layoutKnown(items[index].particleLayout)) return false;
        }
        else if constexpr (HasParticleLayout<Item>::value)
        {
            if (!layoutKnown(items[index].particleLayout)) return false;
        }
    }
    return true;
}

// The buffers that a step cannot do without are there.
bool stepBuffersReadable(const LiberaGpuWorkStepBuffers& buffers)
{
    for (const auto buffer : {buffers.particles, buffers.worldFields, buffers.spawnProgram, buffers.updateProgram, buffers.sceneDepth})
        if (buffer == LIBERA_GPU_WORK_UNBOUND) return false;
    return true;
}

bool particlesReadable(const LiberaGpuWorkInputs& inputs)
{
    if (!sized(inputs.eventsClears, inputs.eventsClearCount) || !sized(inputs.steps, inputs.stepCount) || !sized(inputs.pooled, inputs.pooledCount))
        return false;
    constexpr auto mostParticles = 65535u * 64u; // of one dispatch
    for (auto index = 0u; index < inputs.eventsClearCount; ++index)
        if (inputs.eventsClears[index].copies % 2 != 0) return false;
    for (auto index = 0u; index < inputs.stepCount; ++index)
    {
        const auto& item = inputs.steps[index];
        if (item.values.structSize != sizeof item.values || item.part > LIBERA_GPU_WORK_STEP_UPDATE || item.values.capacity > mostParticles ||
            item.buffers.registers == LIBERA_GPU_WORK_UNBOUND || !stepBuffersReadable(item.buffers)) return false;
    }
    for (auto index = 0u; index < inputs.pooledCount; ++index)
    {
        const auto& item = inputs.pooled[index];
        const auto none = LIBERA_GPU_WORK_UNBOUND;
        if (item.step.structSize != sizeof item.step || item.kind > LIBERA_GPU_WORK_POOLED_BLEND || item.slot >= item.slots ||
            std::uint64_t{item.slots} * item.step.capacity > mostParticles ||
            std::uint64_t{item.slots} * item.step.capacity * item.registerWords > UINT32_MAX) return false;
        if (item.kind == LIBERA_GPU_WORK_POOLED_STEP ? !stepBuffersReadable(item.buffers) : item.buffers.particles == none || item.drawn == none ||
            (item.kind == LIBERA_GPU_WORK_POOLED_BLEND && !(item.alpha >= 1) && item.previous == none)) return false;
    }
    return true;
}

bool stepReadable(const LiberaGpuWorkInputs& inputs)
{
    if (!particlesReadable(inputs)) return false;
    if (!sized(inputs.pointSets, inputs.pointSetCount) || !sized(inputs.installs, inputs.installCount) ||
        !sized(inputs.constraints, inputs.constraintCount) || !sized(inputs.reduces, inputs.reduceCount) || !sized(inputs.gathers, inputs.gatherCount) ||
        !sized(inputs.topologies, inputs.topologyCount) || !sized(inputs.topologyRenders, inputs.topologyRenderCount) ||
        !sized(inputs.topologySurfaces, inputs.topologySurfaceCount) || !sized(inputs.topologyFrames, inputs.topologyFrameCount))
        return false;
    for (auto index = 0u; index < inputs.topologyCount; ++index)
        if (!topologyReadable(inputs.topologies[index])) return false;
    for (auto index = 0u; index < inputs.constraintCount; ++index)
        if (!constraintReadable(inputs.constraints[index])) return false;
    for (auto index = 0u; index < inputs.reduceCount; ++index)
        if (!sourceIs(inputs.reduces[index].source, liberafx::gpu::GpuSourceKind::Points)) return false;
    for (auto index = 0u; index < inputs.pointSetCount; ++index)
        if (!sourceIs(inputs.pointSets[index].source, liberafx::gpu::GpuSourceKind::PointSet)) return false;
    for (auto index = 0u; index < inputs.topologyFrameCount; ++index)
        if (!topologyFrameReadable(inputs.topologyFrames[index])) return false;
    for (auto index = 0u; index < inputs.topologyRenderCount; ++index)
        if (inputs.topologyRenders[index].registers == 0 || inputs.topologyRenders[index].outputStride == 0) return false;
    for (auto index = 0u; index < inputs.topologySurfaceCount; ++index)
        if (inputs.topologySurfaces[index].maxVertices % 6 != 0) return false;
    for (auto index = 0u; index < inputs.constraintCount; ++index)
    {
        const auto& item = inputs.constraints[index];
        if (item.pass > LIBERA_GPU_WORK_CONSTRAINT_SOLVE || (item.topologyCount != 0 && !item.topologies)) return false;
    }
    for (auto index = 0u; index < inputs.gatherCount; ++index)
    {
        const auto& item = inputs.gathers[index];
        if (item.source)
        {
            if (!sourceIs(item.source, liberafx::gpu::GpuSourceKind::ParticleGrid) || !item.source->source->reads(item.particleLayout)) return false;
            continue;
        }
        if (item.channel > 2 || (item.channel == 2 && !liberafx::gpu::validGpuNamedWord(item.customOffset, item.customWidth, item.particleLayout))) return false;
        for (const auto cells : item.dims)
            if (cells == 0 || cells > 64) return false; // field-kinds.md: the most on an axis
    }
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

// A source of a fluid asks for its read-back before the step, which writes the entry; a tag without an entry is given up.
class FluidTag final
{
public:
    FluidTag(LiberaGpuSourceHandle source, const float (&domainToEffect)[16], bool wanted)
        : source_(source ? source->source.get() : nullptr)
    {
        auto matrix = liberafx::gpu::ReadbackStamp{};
        std::copy_n(domainToEffect, 16, matrix.begin());
        if (source_ && wanted) tag = source_->ask(matrix);
    }
    void made(const work::Builder& builder)
    {
        if (tag != 0 && std::none_of(builder.readbacks.begin(), builder.readbacks.end(), [&](const auto& item) { return item.tag == tag; }))
            source_->lose(tag);
    }
    std::uint32_t tag = 0;

private:
    liberafx::gpu::GpuSource* source_;
};

void addFluid3D(work::Builder& builder, LiberaGpuWorkFluid3D& item)
{
    auto settings = liberafx::gpu::Fluid3DSettings{};
    item.valid = item.recorded = item.substeps = 0;
    if (!interop_fluid_detail::read(item.settings, settings)) return;
    auto input = work::Fluid3DStep{};
    input.delta = item.delta;
    std::copy(item.domainToEffect, item.domainToEffect + 16, input.domainToEffect);
    static_assert(sizeof item.fields == sizeof input.fields);
    std::copy(item.fields, item.fields + 8, input.fields);
    input.nodes = item.nodes;
    input.worldFields = item.worldFields;
    input.worldFieldWords = item.worldFieldWords;
    input.seed = item.seed;
    input.sprayCount = item.sprayCount;
    input.sprays = reinterpret_cast<const work::Fluid3DSpray*>(item.sprays);
    input.cells = item.cells;
    input.cellSlots = item.cellSlots;
    input.cellSize = item.cellSize;
    input.cellsTag = item.cellsTag;
    input.cpuGrid = item.cpuGrid;
    input.cpuGridTag = item.cpuGridTag;
    input.gpuGrid = item.gpuGrid;
    input.volumeFields = item.volumeFields;
    input.volumeHeat = item.volumeHeat;
    auto cells = FluidTag(item.cellsSource, item.domainToEffect, item.stop == 0), grid = FluidTag(item.gridSource, item.domainToEffect, item.stop == 0);
    if (item.cellsSource)
    {
        const auto& source = *item.cellsSource->source;
        input.cells = work::kLbUnbound;
        input.cellsMade = cells.tag != 0;
        input.cellsTag = cells.tag;
        input.cellSlots = source.slots();
        input.cellSize = static_cast<float>(source.cell());
    }
    if (item.gridSource)
    {
        input.cpuGrid = grid.tag != 0;
        input.cpuGridTag = grid.tag;
    }
    auto state = work::Fluid3DWork{};
    std::memcpy(&state, item.state, sizeof state);
    builder.owner = item.owner;
    if (item.stop)
    {
        work::addFluid3DStop(builder, state, settings, input);
        item.valid = 1;
    }
    else
    {
        const auto made = work::addFluid3DStep(builder, state, settings, input);
        item.valid = made.valid;
        item.recorded = made.recorded;
        item.substeps = made.substeps;
    }
    cells.made(builder);
    grid.made(builder);
    std::memcpy(item.state, &state, sizeof state);
}

void addFluid2D(work::Builder& builder, LiberaGpuWorkFluid2D& item)
{
    auto settings = liberafx::gpu::Fluid2DSettings{};
    item.valid = item.recorded = item.substeps = 0;
    if (!interop_fluid_detail::read(item.settings, settings)) return;
    auto input = work::Fluid2DStep{};
    input.delta = item.delta;
    std::copy(item.domainToEffect, item.domainToEffect + 16, input.domainToEffect);
    static_assert(sizeof item.fields == sizeof input.fields);
    std::copy(item.fields, item.fields + 7, input.fields);
    input.dye = item.dye;
    input.raw = item.raw;
    input.color = item.color;
    input.worldFields = item.worldFields;
    input.worldFieldWords = item.worldFieldWords;
    input.sourceMap = item.sourceMap;
    input.sourceMapWhole = item.sourceMapWhole;
    input.sourceMapFromBottom = item.sourceMapFromBottom;
    input.cpuGrid = item.cpuGrid;
    input.cpuGridTag = item.cpuGridTag;
    input.gpuGrid = item.gpuGrid;
    auto grid = FluidTag(item.gridSource, item.domainToEffect, true);
    if (item.gridSource)
    {
        input.cpuGrid = grid.tag != 0;
        input.cpuGridTag = grid.tag;
    }
    auto state = work::Fluid2DWork{};
    std::memcpy(&state, item.state, sizeof state);
    builder.owner = item.owner;
    const auto made = work::addFluid2DStep(builder, state, settings, input);
    item.valid = made.valid;
    item.recorded = made.recorded;
    item.substeps = made.substeps;
    grid.made(builder);
    std::memcpy(item.state, &state, sizeof state);
}

bool fluidsReadable(const LiberaGpuWorkInputs& inputs)
{
    if (!sized(inputs.fluid3Ds, inputs.fluid3DCount) || !sized(inputs.fluid2Ds, inputs.fluid2DCount)) return false;
    for (auto index = 0u; index < inputs.fluid2DCount; ++index)
        if (!inputs.fluid2Ds[index].settings || !inputs.fluid2Ds[index].state ||
            !sourceIs(inputs.fluid2Ds[index].gridSource, liberafx::gpu::GpuSourceKind::FluidGrid)) return false;
    for (auto index = 0u; index < inputs.fluid3DCount; ++index)
    {
        const auto& item = inputs.fluid3Ds[index];
        if (!item.settings || !item.state || (item.sprayCount && !item.sprays) ||
            !sourceIs(item.cellsSource, liberafx::gpu::GpuSourceKind::Points) || !sourceIs(item.gridSource, liberafx::gpu::GpuSourceKind::FluidGrid) ||
            (item.volumeFields == LIBERA_GPU_WORK_UNBOUND) != (item.volumeHeat == LIBERA_GPU_WORK_UNBOUND)) return false;
    }
    return true;
}

bool lightsReadable(const LiberaGpuWorkInputs& inputs)
{
    if (!sized(inputs.lights, inputs.lightsCount)) return false;
    for (auto index = 0u; index < inputs.lightsCount; ++index)
    {
        const auto& item = inputs.lights[index];
        if (item.cpuLights > item.room || !sized(item.cards, item.cardCount)) return false;
    }
    return true;
}

void addLights(work::Builder& builder, std::vector<work::LightRowsCard>& cards, const LiberaGpuWorkLights& item)
{
    cards.clear();
    for (auto index = 0u; index < item.cardCount; ++index)
    {
        const auto& from = item.cards[index];
        auto card = work::LightRowsCard{from.outputs, from.count, from.outputStride, from.position, from.color, from.brightness, from.radius, {}, from.unitsPerMetre};
        static_assert(sizeof card.toCamera == sizeof from.toCamera);
        std::memcpy(card.toCamera, from.toCamera, sizeof card.toCamera);
        cards.push_back(card);
    }
    auto input = work::LightRowsInput{};
    input.cpuLights = item.cpuLights;
    input.room = item.room;
    input.cardCount = item.cardCount;
    input.cards = cards.data();
    work::addLightRows(builder, input, item.lights, item.counts);
}

bool picturesReadable(const LiberaGpuWorkInputs& inputs)
{
    if (!sized(inputs.fluid3DLights, inputs.fluid3DLightCount) || !sized(inputs.procedurals, inputs.proceduralCount)) return false;
    for (auto index = 0u; index < inputs.fluid3DLightCount; ++index)
    {
        const auto& item = inputs.fluid3DLights[index];
        if (!item.plan || item.plan->structSize != sizeof *item.plan || item.plan->cells[0] == 0 || item.plan->cells[1] == 0 || item.plan->cells[2] == 0 ||
            (item.plan->embers != 0 && item.embers == LIBERA_GPU_WORK_UNBOUND)) return false;
    }
    for (auto index = 0u; index < inputs.proceduralCount; ++index)
        if (inputs.procedurals[index].firstLine >= inputs.procedurals[index].resolution || inputs.procedurals[index].lines == 0) return false;
    return true;
}

void addFluid3DLight(work::Builder& builder, const LiberaGpuWorkFluid3DLight& item)
{
    auto plan = liberafx::gpu::Fluid3DLightPlan{};
    std::copy(item.plan->cells, item.plan->cells + 3, plan.cells);
    plan.embers = item.plan->embers;
    plan.lights = item.plan->lights;
    static_assert(sizeof plan.grid == sizeof item.plan->grid);
    std::memcpy(plan.grid.data(), item.plan->grid, sizeof plan.grid);
    static_assert(sizeof plan.points == sizeof item.plan->points);
    std::memcpy(plan.points.data(), item.plan->points, sizeof plan.points);
    auto textures = work::Fluid3DLightTextures{};
    textures.fields = item.fields;
    textures.heat = item.heat;
    textures.embers = item.embers;
    textures.grid = item.grid;
    textures.unread = item.unread;
    textures.unwritten = item.unwritten;
    work::addFluid3DLight(builder, plan, textures);
}

void addProcedural(work::Builder& builder, const LiberaGpuWorkProcedural& item)
{
    auto input = work::ProceduralBandInput{};
    input.stepCount = item.stepCount;
    input.result = item.result;
    input.resolution = item.resolution;
    input.localTime = item.localTime;
    input.firstLine = item.firstLine;
    input.lines = item.lines;
    input.rows = item.rows;
    input.output = item.output;
    input.textures = item.textures;
    work::addProceduralBand(builder, input);
}

} // namespace interop_gpu_work_detail
using namespace interop_gpu_work_detail;

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_topology_sizes(const LiberaGpuWorkTopology* topology, LiberaGpuWorkTopologySizes* outSizes)
{
    if (!topology || !outSizes || outSizes->structSize != sizeof(LiberaGpuWorkTopologySizes) || topology->structSize != sizeof(LiberaGpuWorkTopology) ||
        (topology->payload ? !drawOf(*topology) : topology->subdivisions == 0))
        return LIBERA_INVALID_ARGUMENT;
    const auto sizes = work::topologySizes(topologyInput(*topology));
    *outSizes = {sizeof(LiberaGpuWorkTopologySizes), sizes.history, sizes.meta, sizes.points, sizes.segments, sizes.counters, sizes.drawnPoints,
        sizes.drawnSegments, sizes.drawnCounters, sizes.starts, sizes.ranks, sizes.outputs};
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid2d_needs_step(const LiberaFluid2DSettings* settings, LiberaGpuWorkFluid2DState* state,
    uint32_t readers, uint32_t lost, uint32_t* outNeeds)
{
    auto known = liberafx::gpu::Fluid2DSettings{};
    if (!state || !outNeeds || !interop_fluid_detail::read(settings, known)) return LIBERA_INVALID_ARGUMENT;
    auto memory = work::Fluid2DWork{};
    std::memcpy(&memory, state, sizeof memory);
    *outNeeds = work::fluid2DNeedsStep(memory, known, readers, lost != 0) ? 1 : 0;
    std::memcpy(state, &memory, sizeof memory);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid2d_waits(const LiberaFluid2DSettings* settings, LiberaGpuWorkFluid2DState* state,
    uint32_t readers, uint32_t whole, uint32_t* outWaits)
{
    auto known = liberafx::gpu::Fluid2DSettings{};
    if (!state || !outWaits || whole > 1 || !interop_fluid_detail::read(settings, known)) return LIBERA_INVALID_ARGUMENT;
    auto memory = work::Fluid2DWork{};
    std::memcpy(&memory, state, sizeof memory);
    *outWaits = work::fluid2DWaitsForMap(memory, known, readers, whole != 0) ? 1 : 0;
    std::memcpy(state, &memory, sizeof memory);
    return LIBERA_OK;
}

namespace gpu_work_interop_detail
{
template <typename Work, typename Settings, typename From, typename State>
LiberaResult pace(const From* settings, State* state, std::uint64_t picture, double* delta, std::uint32_t* outHeld)
{
    auto known = Settings{};
    if (!state || !delta || !outHeld || !interop_fluid_detail::read(settings, known)) return LIBERA_INVALID_ARGUMENT;
    auto memory = Work{};
    std::memcpy(&memory, state, sizeof memory);
    const auto paced = work::paceFluid(memory, known, *delta, picture);
    std::memcpy(state, &memory, sizeof memory);
    *delta = paced.delta;
    *outHeld = paced.held ? 1 : 0;
    return LIBERA_OK;
}
} // namespace gpu_work_interop_detail

LiberaResult LIBERA_INTEROP_CALL libera_fluid2d_pace(const LiberaFluid2DSettings* settings, LiberaGpuWorkFluid2DState* state, uint64_t picture,
    double* inOutDelta, uint32_t* outHeld)
{
    return gpu_work_interop_detail::pace<work::Fluid2DWork, liberafx::gpu::Fluid2DSettings>(settings, state, picture, inOutDelta, outHeld);
}

LiberaResult LIBERA_INTEROP_CALL libera_fluid3d_pace(const LiberaFluid3DSettings* settings, LiberaGpuWorkFluid3DState* state, uint64_t picture,
    double* inOutDelta, uint32_t* outHeld)
{
    return gpu_work_interop_detail::pace<work::Fluid3DWork, liberafx::gpu::Fluid3DSettings>(settings, state, picture, inOutDelta, outHeld);
}

void LIBERA_INTEROP_CALL libera_fluids_finished(void)
{
    liberafx::gpu::FluidBudget::shared().finished();
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_fluid3d_needs_step(const LiberaFluid3DSettings* settings, const uint32_t* words, uint32_t wordCount,
    const float* domainToEffect, uint64_t* shape, uint32_t* outNeeds)
{
    auto known = liberafx::gpu::Fluid3DSettings{};
    if (!domainToEffect || !shape || !outNeeds || (wordCount != 0 && !words) || !interop_fluid_detail::read(settings, known)) return LIBERA_INVALID_ARGUMENT;
    float rows[16];
    std::copy(domainToEffect, domainToEffect + 16, rows);
    *outNeeds = work::fluid3DNeedsStep(*shape, known, words, wordCount, rows) ? 1 : 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_work_create(LiberaGpuWorkHandle* outWork)
{
    if (!outWork) return LIBERA_INVALID_ARGUMENT;
    *outWork = 0;
    try
    {
        auto maker = std::make_unique<Maker>();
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
        !sized(inputs->metaballs, inputs->metaballsCount) || !sized(inputs->boxes, inputs->boxCount) || !sized(inputs->reaches, inputs->reachCount) ||
        !sized(inputs->mirrored, inputs->mirroredCount) ||
        !stepReadable(*inputs) || !fluidsReadable(*inputs) || !lightsReadable(*inputs) || !picturesReadable(*inputs))
        return LIBERA_INVALID_ARGUMENT;
    if (!readable(*inputs, inputs->instances, inputs->instancesCount) || !readable(*inputs, inputs->parameters, inputs->parametersCount) ||
        !readable(*inputs, inputs->modelPlaces, inputs->modelPlacesCount)) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < inputs->modelPlacesCount; ++index)
        if (!inputs->modelPlaces[index].state) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < inputs->graphCount; ++index)
    {
        const auto& graph = inputs->graphs[index];
        if (graph.registers == 0 || graph.outputStride == 0 ||
            (graph.segments == LIBERA_GPU_WORK_UNBOUND) != (graph.segmentOf == LIBERA_GPU_WORK_UNBOUND)) return LIBERA_INVALID_ARGUMENT;
    }
    for (auto index = 0u; index < inputs->metaballsCount; ++index)
        if (inputs->metaballs[index].maxVertices == 0) return LIBERA_INVALID_ARGUMENT;
    if (!rowsKnown(*inputs, false)) return LIBERA_INVALID_ARGUMENT;
    auto* maker = find(handle);
    if (!maker) return LIBERA_INVALID_HANDLE;
    auto* builder = &maker->builder;
    builder->reset();
    auto sources = ListSources(*inputs);
    try
    {
        for (auto index = 0u; index < inputs->fluid3DCount; ++index) addFluid3D(*builder, inputs->fluid3Ds[index]);
        for (auto index = 0u; index < inputs->fluid2DCount; ++index) addFluid2D(*builder, inputs->fluid2Ds[index]);
        addStep(*builder, maker->pooled, *inputs);
        for (auto index = 0u; index < inputs->blendCount; ++index) addBlend(*builder, inputs->blends[index]);
        for (auto index = 0u; index < inputs->graphCount; ++index) addGraph(*builder, inputs->graphs[index]);
        if (!rowsKnown(*inputs, true)) return LIBERA_INVALID_ARGUMENT;
        for (auto index = 0u; index < inputs->sortCount; ++index) addSort(*builder, *inputs, inputs->sorts[index]);
        for (auto index = 0u; index < inputs->instancesCount; ++index) addInstances(*builder, *inputs, inputs->instances[index]);
        for (auto index = 0u; index < inputs->modelPlacesCount; ++index)
            addModelPlaces(*builder, inputs->modelPlaces[index], orderOf(*inputs, inputs->modelPlaces[index].sort));
        for (auto index = 0u; index < inputs->parametersCount; ++index)
            if (!addParameters(*builder, *inputs, inputs->parameters[index])) return LIBERA_INVALID_ARGUMENT;
        for (auto index = 0u; index < inputs->metaballsCount; ++index) addMetaballs(*builder, *inputs, inputs->metaballs[index]);
        for (auto index = 0u; index < inputs->topologySurfaceCount; ++index) addTopologySurface(*builder, inputs->topologySurfaces[index]);
        for (auto index = 0u; index < inputs->boxCount; ++index) addBox(*builder, inputs->boxes[index]);
        for (auto index = 0u; index < inputs->reachCount; ++index) addReach(*builder, *inputs, inputs->reaches[index]);
        for (auto index = 0u; index < inputs->mirroredCount; ++index) addMirrored(*builder, inputs->mirrored[index]);
        for (auto index = 0u; index < inputs->lightsCount; ++index) addLights(*builder, maker->lightCards, inputs->lights[index]);
        for (auto index = 0u; index < inputs->fluid3DLightCount; ++index) addFluid3DLight(*builder, inputs->fluid3DLights[index]);
        for (auto index = 0u; index < inputs->proceduralCount; ++index) addProcedural(*builder, inputs->procedurals[index]);
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
    sources.kept = true;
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
