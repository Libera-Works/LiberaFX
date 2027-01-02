#include "LbGpuWorkBuild.h"

#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace liberafx::gpu_work {
namespace gpu_work_detail {

// GpuParticleSort.shader.json: resources, kernels and constants in its order.
enum SortSlot : std::uint32_t { Particles, Outputs, Keys, Plan, Digits, Counts, kLbSortSlots };
enum SortKernel : std::uint32_t { KeysKernel, StepKernel, ClearKernel, DigitsKernel, OffsetsKernel, BasesKernel, ScatterKernel };

struct SortConstants {
    std::uint32_t capacity, particleBase, particleLayout, padding;
    std::uint32_t info[4];
    std::uint32_t pass[4];
    float camera[2][4];
};
static_assert(sizeof(SortConstants) == 5 * 16 && offsetof(SortConstants, info) == 16); // five vectors of the shader

// GpuSpriteInstances.shader.json and GpuModelInstances.shader.json: these, then the rows.
struct InstancesHead {
    std::uint32_t capacity, outputStride, particleBase, particleLayout;
    std::int32_t slots[4];
    std::int32_t moreSlots[4];
};
struct SpriteInstancesConstants {
    InstancesHead head;
    std::uint32_t spriteInfo[4];
    float rows[6][4];
};
struct ModelInstancesConstants {
    InstancesHead head;
    float rows[6][4];
};
static_assert(sizeof(SpriteInstancesConstants) == 160 && sizeof(ModelInstancesConstants) == 144);

// GpuRenderGraph.shader.json and GpuRenderGraphBatch.shader.json.
struct RenderGraphConstants {
    std::uint32_t capacity, outputStride;
    float time, sizeScale;
    float rows[8][4];
    std::uint32_t qualityTier, particleBase;
    float finishTime, finishProgress;
    float projection[4];
    std::uint32_t particleLayout;
    float normalizedAge;
    std::uint32_t padding[2];
    float clock[4];
};
struct RenderGraphBatchConstants {
    std::uint32_t capacity, outputStride;
    float time;
    std::uint32_t padding;
    float projection[4];
    std::uint32_t positionSlot, particleLayout, end[2];
};
static_assert(sizeof(RenderGraphConstants) == 208 && sizeof(RenderGraphBatchConstants) == 48);

// The table of drawn slots. A draw that is not sorted never reads it, but an engine wants a buffer there: one entry, whatever is in it.
auto orderTable(Builder& builder, std::uint32_t order, Module module, std::uint32_t slot) -> std::uint32_t
{
    return order != kLbUnbound ? given(builder, order, module, slot) : made(builder, 8, 1, module, slot);
}

auto instancesHead(const InstancesInput& input) noexcept -> InstancesHead
{
    return {input.count, input.outputStride, input.particleBase, input.particleLayout, {input.position, input.right, input.up, 0}, {0, input.color, 0, 0}};
}

struct ParticleBlendConstants {
    std::uint32_t capacity;
    float alpha;
    std::uint32_t particleBase, particleLayout;
};
static_assert(sizeof(ParticleBlendConstants) == 16);

struct LiveInstancesConstants {
    std::uint32_t capacity, particleBase, parts, particleLayout;
};
static_assert(sizeof(LiveInstancesConstants) == 16);

struct ReachConstants {
    std::uint32_t count, outputStride, offsetSlot;
    float units;
    float boxMin[4], boxMax[4], meshCentre[4], meshExtent[4];
};
static_assert(sizeof(ReachConstants) == 5 * 16);

struct MirroredModelsConstants {
    std::uint32_t count;
    float firstRow;
    std::uint32_t padding[2];
};

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void Builder::reset() noexcept
{
    resources.clear();
    bindings.clear();
    dispatches.clear();
    data.clear();
    repeats.clear();
    readbacks.clear();
    owner = 0;
}

auto Builder::view() const noexcept -> List
{
    auto list = List{};
    list.resourceCount = static_cast<std::uint32_t>(resources.size());
    list.bindingCount = static_cast<std::uint32_t>(bindings.size());
    list.dispatchCount = static_cast<std::uint32_t>(dispatches.size());
    list.dataSize = data.size();
    list.resources = resources.data();
    list.bindings = bindings.data();
    list.dispatches = dispatches.data();
    list.data = data.data();
    list.repeatCount = static_cast<std::uint32_t>(repeats.size());
    list.readbackCount = static_cast<std::uint32_t>(readbacks.size());
    list.repeats = repeats.data();
    list.readbacks = readbacks.data();
    return list;
}

auto sortTableSize(std::uint32_t count) noexcept -> std::uint32_t
{
    auto size = 1u;
    while (size < count) size <<= 1;
    return size;
}

void sortPlanWords(const GpuParticleSortPlan& plan, std::uint32_t (&words)[kLbSortPlanWords]) noexcept
{
    std::memset(words, 0, sizeof words);
    words[0] = plan.method;
    words[1] = plan.digits;
    words[2] = plan.cellsPerAxis;
    words[3] = plan.mode;
    std::memcpy(words + 4, plan.boxMin, sizeof plan.boxMin);
    std::memcpy(words + 7, plan.invCell, sizeof plan.invCell);
    std::memcpy(words + 10, &plan.keyMin, sizeof plan.keyMin);
    std::memcpy(words + 11, &plan.keyScale, sizeof plan.keyScale);
    static_assert(16 + kLbParticleSortMaxDigits == kLbSortPlanWords);
    std::memcpy(words + 16, plan.cellRanks, sizeof plan.cellRanks);
}

// The plan of this frame; false: sort exactly.
static auto makeSortPlan(const SortInput& input, std::uint32_t (&words)[kLbSortPlanWords]) -> bool
{
    if (input.plan)
    {
        std::memcpy(words, input.plan, sizeof words);
        return words[0] != 0;
    }
    if (input.method == 0 || input.hasBox == 0) return false;
    double view[16];
    std::copy(input.view, input.view + 16, view);
    const auto settings = ParticleSortSettings{static_cast<ParticleSortMode>(input.mode), static_cast<ParticleSortMethod>(input.method), input.resolution};
    auto plan = GpuParticleSortPlan{};
    if (particleSortPlan(settings, view, input.boxCenter, input.boxExtent, plan) != Result::Ok || plan.method == 0) return false;
    sortPlanWords(plan, words);
    return true;
}

auto addParticleSort(Builder& builder, const SortInput& input, std::uint32_t particles, std::uint32_t outputs) -> std::uint32_t
{
    if (input.mode == 0 || input.mode > 4 || input.count < 2) return kLbUnbound;
    std::uint32_t plan[kLbSortPlanWords];
    const auto approximate = makeSortPlan(input, plan);
    const auto size = sortTableSize(input.count);
    constexpr auto module = Module::ParticleSort;
    const auto keys = made(builder, 8, size, module, Keys);
    const auto particleResource = given(builder, particles, module, Particles), outputResource = given(builder, outputs, module, Outputs);
    std::uint32_t bound[kLbSortSlots] = {particleResource, outputResource, keys, kLbUnbound, kLbUnbound, kLbUnbound};
    auto constants = SortConstants{input.count, input.particleBase, input.particleLayout, 0, {input.outputStride, input.positionSlot, input.mode, size}, {}, {}};
    for (auto axis = 0; axis < 3; ++axis)
    {
        constants.camera[0][axis] = input.view[axis * 4 + 3];
        constants.camera[1][axis] = input.view[axis * 4 + 2];
    }

    auto step = 0u;
    auto bindings = 0u;
    const auto dispatch = [&](std::uint32_t kernel, std::uint32_t groups, std::uint32_t constantOffset) {
        auto item = Dispatch{};
        item.module = static_cast<std::uint32_t>(Module::ParticleSort);
        item.kernel = kernel;
        item.stage = static_cast<std::uint32_t>(Stage::Sort);
        item.step = step++;
        item.bindings = bindings;
        item.constants = constantOffset;
        item.constantsSize = sizeof(SortConstants);
        item.groups[0] = groups;
        builder.dispatches.push_back(item);
    };
    const auto bind = [&] {
        bindings = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), bound, bound + kLbSortSlots);
    };

    if (approximate)
    {
        // #226 Cells / Buckets: a counting sort by Core's plan (particle-sort-methods.md §5), in blocks of 256 slots.
        const auto blocks = (input.count + 255u) / 256u;
        const auto digits = plan[1];
        const auto countWords = (digits + 1) * (blocks + 2);
        auto item = Resource{};
        item.stride = 4;
        item.count = kLbSortPlanWords;
        item.slot = Plan;
        item.dataOffset = append(builder.data, plan, sizeof plan);
        item.dataSize = sizeof plan;
        bound[Plan] = resource(builder, item);
        item.dataOffset = item.dataSize = 0;
        item.count = input.count;
        item.slot = Digits;
        bound[Digits] = resource(builder, item);
        item.count = countWords;
        item.slot = Counts;
        bound[Counts] = resource(builder, item);
        bind();
        constants.pass[0] = blocks;
        const auto offset = append(builder.data, &constants, sizeof constants);
        dispatch(ClearKernel, groupsFor(std::max(countWords, size)), offset);
        dispatch(DigitsKernel, groupsFor(input.count), offset);
        dispatch(OffsetsKernel, groupsFor(digits + 1), offset);
        dispatch(BasesKernel, 1, offset);
        dispatch(ScatterKernel, groupsFor(input.count), offset);
        return keys;
    }
    bind();
    const auto groups = groupsFor(size);
    dispatch(KeysKernel, groups, append(builder.data, &constants, sizeof constants));
    // log2(N)(log2(N)+1)/2 compare-exchange passes of the bitonic network.
    for (auto k = 2u; k <= size && k != 0; k <<= 1)
        for (auto j = k >> 1; j > 0; j >>= 1)
        {
            constants.pass[0] = j;
            constants.pass[1] = k;
            dispatch(StepKernel, groups, append(builder.data, &constants, sizeof constants));
        }
    return keys;
}

auto addInstanceParameters(Builder& builder, const draw::MaterialParameterPass& pass, std::uint32_t outputs, std::uint32_t order,
    const IndirectGroups& indirect) -> std::uint32_t
{
    auto constants = draw::MaterialParameterConstants{}; // GpuInstanceParameters.shader.json
    if (!draw::materialParameterConstants(pass, constants)) return kLbUnbound;
    auto world = false;
    for (auto block = 0u; block < constants.blocks; ++block)
        world = world || (constants.offsets[block] != 0xffffffffu && (constants.offsets[block] & draw::kLbWorldPortBit) != 0);
    const auto instances = pass.capacity * pass.parts;
    const auto outputResource = given(builder, outputs, Module::InstanceParameters, 0), orderResource = orderTable(builder, order, Module::InstanceParameters, 1);
    const auto channels = made(builder, 16, instances * constants.blocks, Module::InstanceParameters, 2);
    addStep(builder, Module::InstanceParameters, world ? 1 : 0, Stage::InstanceParameters, {outputResource, orderResource, channels}, constants, instances);
    setIndirect(builder, indirect, Module::InstanceParameters);
    return channels;
}

auto renderGraphBytes(const RenderGraphInput& input) noexcept -> std::uint64_t
{
    auto registers = input.registers;
    if (registers == 0 && input.packet && input.packetSize >= 64)
        for (auto byte = 0u; byte < 4; ++byte) registers |= static_cast<std::uint32_t>(input.packet[16 + byte]) << byte * 8;
    return std::uint64_t{input.count} * registers * 4;
}

auto addRenderGraph(Builder& builder, const RenderGraphInput& input, const RenderGraphBuffers& buffers) -> std::uint32_t
{
    const auto registerBytes = renderGraphBytes(input);
    if (input.outputStride == 0 || registerBytes == 0 || registerBytes > kLbEffectMemoryBytes) return kLbUnbound;
    const auto module = buffers.segments != kLbUnbound ? Module::RenderGraphBatch : Module::RenderGraph;
    const auto particles = given(builder, buffers.particles, module, 0);
    const auto program = given(builder, buffers.program, module, 1);
    const auto registers = made(builder, 4, static_cast<std::uint32_t>(registerBytes / 4), module, 2); // #225: words
    // Not cleared, and no reader can meet an old row, whether it looks at Alive or not (the parameters, the reach of a World Offset): the kernel
    // writes the row of every particle below count, zeros for a dead one (GpuRenderGraphEval.lsl, also in a batch) and every float for a living
    // one (gpu::payload refuses a program that leaves one out).
    const auto outputs = made(builder, 4, input.count * input.outputStride, module, 3);
    if (buffers.segments != kLbUnbound)
    {
        const auto segments = given(builder, buffers.segments, module, 4), segmentOf = given(builder, buffers.segmentOf, module, 5);
        auto constants = RenderGraphBatchConstants{input.count, input.outputStride, input.time, 0, {}, input.positionSlot, input.particleLayout, {}};
        std::memcpy(constants.projection, input.projection, sizeof constants.projection);
        addStep(builder, module, 0, Stage::RenderGraph, {particles, program, registers, outputs, segments, segmentOf}, constants, input.count);
        return outputs;
    }
    auto constants = RenderGraphConstants{input.count, input.outputStride, input.time, input.sizeScale, {}, input.qualityTier, input.particleBase,
        input.finishTime, input.finishProgress, {}, input.particleLayout, input.clock[4], {}, {}};
    std::memcpy(constants.clock, input.clock, sizeof constants.clock);
    std::memcpy(constants.rows[0], input.view, sizeof input.view);
    std::memcpy(constants.rows[4], input.draw, sizeof input.draw);
    std::memcpy(constants.projection, input.projection, sizeof constants.projection);
    addStep(builder, module, 0, Stage::RenderGraph, {particles, program, registers, outputs}, constants, input.count);
    return outputs;
}

auto addSpriteInstances(Builder& builder, const InstancesInput& input, const InstanceBuffers& buffers, const IndirectGroups& indirect) -> SpriteResources
{
    constexpr auto module = Module::SpriteInstances;
    auto constants = SpriteInstancesConstants{instancesHead(input), {input.parts, input.frameBlend, input.animation, input.sorted}, {}};
    constants.head.moreSlots[0] = input.size;
    constants.head.moreSlots[2] = static_cast<std::int32_t>(input.cpuSprite);
    std::memcpy(constants.rows, input.rows, sizeof constants.rows);
    const auto instances = input.count * input.parts;
    const auto particles = given(builder, buffers.particles, module, 0), outputs = given(builder, buffers.outputs, module, 1);
    const auto timeline = buffers.timeline != kLbUnbound ? given(builder, buffers.timeline, module, 2) : zeros(builder, 16, module, 2);
    const auto rows = given(builder, buffers.instances, module, 3);
    const auto channels = made(builder, gpu::kLbDrawnRowBytes, instances * gpu::kLbSpriteChannelsRowCount, module, 4);
    const auto order = orderTable(builder, buffers.order, module, 5);
    const auto drawnSlots = made(builder, 4, instances, module, 6);
    addStep(builder, module, 0, Stage::SpriteInstances, {particles, outputs, timeline, rows, channels, order, drawnSlots}, constants, instances);
    setIndirect(builder, indirect, module);
    return {channels, drawnSlots};
}

void addModelInstances(Builder& builder, const InstancesInput& input, const InstanceBuffers& buffers, const IndirectGroups& indirect)
{
    constexpr auto module = Module::ModelInstances;
    auto constants = ModelInstancesConstants{instancesHead(input), {}};
    constants.head.slots[3] = input.zAxis;
    constants.head.moreSlots[0] = input.scale;
    constants.head.moreSlots[2] = static_cast<std::int32_t>(input.sorted);
    std::memcpy(constants.rows, input.rows, sizeof constants.rows);
    const auto particles = given(builder, buffers.particles, module, 0), outputs = given(builder, buffers.outputs, module, 1);
    const auto rows = given(builder, buffers.instances, module, 2), order = orderTable(builder, buffers.order, module, 3);
    addStep(builder, module, 0, Stage::ModelInstances, {particles, outputs, rows, order}, constants, input.count);
    setIndirect(builder, indirect, module);
}

void addParticleBlend(Builder& builder, const ParticleBlendInput& input, std::uint32_t particles, std::uint32_t previous, std::uint32_t drawn)
{
    if (input.capacity == 0) return;
    constexpr auto module = Module::ParticleBlend;
    const auto now = given(builder, particles, module, 0), before = given(builder, previous, module, 1), mixed = given(builder, drawn, module, 2);
    addStep(builder, module, 0, Stage::None, {now, before, mixed},
        ParticleBlendConstants{input.capacity, input.alpha < 1.0f ? input.alpha : 1.0f, input.particleBase, input.particleLayout}, input.capacity);
}

void addLiveInstances(Builder& builder, const LiveInstancesInput& input, const LiveInstancesBuffers& buffers)
{
    if (input.capacity == 0) return;
    constexpr auto module = Module::LiveInstances;
    enum : std::uint32_t { Mark, Blocks, Finish, Compact };
    const auto words = (input.capacity + 31) / 32, blocks = (words + 127) / 128;
    const auto particles = given(builder, buffers.particles, module, 0), live = made(builder, 4, words + blocks, module, 1);
    const auto bound = bind(builder, {particles, live, given(builder, buffers.order, module, 2), given(builder, buffers.counts, module, 3)});
    const auto constants = LiveInstancesConstants{input.capacity, input.particleBase, std::max(input.parts, 1u), input.particleLayout};
    const auto values = append(builder.data, &constants, sizeof constants);
    const auto add = [&](std::uint32_t kernel, std::uint32_t step, std::uint32_t groups) {
        addDispatch(builder, module, kernel, Stage::None, step, bound, values, sizeof constants, groups);
    };
    add(Mark, 0, groupsFor(words));
    if (blocks > 1) add(Blocks, 1, groupsFor(blocks));
    add(Finish, 2, 1);
    if (input.sorted == 0) add(Compact, 2, groupsFor(words)); // reads what Finish reads and writes another buffer
}

auto addReach(Builder& builder, const ReachInput& input, std::uint32_t instances, std::uint32_t outputs) -> std::uint32_t
{
    if (input.instances == 0) return kLbUnbound;
    constexpr auto module = Module::Reach;
    auto constants = ReachConstants{input.instances, input.outputStride, input.offsetSlot, input.unitsPerMetre, {}, {}, {}, {}};
    std::memcpy(constants.boxMin, input.boxMin, sizeof input.boxMin);
    std::memcpy(constants.boxMax, input.boxMax, sizeof input.boxMax);
    std::memcpy(constants.meshCentre, input.meshCentre, sizeof input.meshCentre);
    std::memcpy(constants.meshExtent, input.meshExtent, sizeof input.meshExtent);
    const auto rows = given(builder, instances, module, 0), reach = made(builder, 4, 2, module, 1);
    builder.resources[reach].clear = 1;
    addStep(builder, module, 0, Stage::None, {rows, reach, kLbUnbound}, constants, input.instances);
    if (outputs == kLbUnbound || input.particles == 0) return reach;
    constants.count = input.particles;
    addStep(builder, module, 1, Stage::None, {rows, reach, given(builder, outputs, module, 2)}, constants, input.particles);
    return reach;
}

auto addMirroredModels(Builder& builder, const MirroredModelsInput& input, std::uint32_t instances, std::uint32_t mirrored, const IndirectGroups& indirect)
    -> std::uint32_t
{
    const auto looks = input.turn < kLbMirrorLookTurns || input.turn % kLbMirrorLookTurns == 0;
    if (input.instances == 0 || (input.split == 0 && !looks)) return kLbUnbound;
    constexpr auto module = Module::MirroredModels;
    const auto rows = given(builder, instances, module, 0), moved = input.split != 0 ? given(builder, mirrored, module, 1) : kLbUnbound;
    const auto seen = made(builder, 4, 1, module, 2);
    builder.resources[seen].clear = 1;
    addStep(builder, module, input.split != 0 ? 1 : 0, Stage::None, {rows, moved, seen}, MirroredModelsConstants{input.instances, input.firstRow, {}}, input.instances);
    setIndirect(builder, indirect, module);
    return seen;
}

auto reachOf(const std::uint32_t words[2]) noexcept -> double
{
    // First: 0, or the bits of the reach + 1. Second: the bits of the longest World Offset.
    if (words[0] == 0) return -1;
    const std::uint32_t bits[2] = {words[0] - 1, words[1]};
    float values[2];
    std::memcpy(values, bits, sizeof values);
    return static_cast<double>(values[0]) + values[1];
}

} // namespace liberafx::gpu_work
