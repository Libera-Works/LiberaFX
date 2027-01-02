// The strips between GPU particles as work lists (#82, #277, #409, #574; GpuTopology.lsl, GpuTopologyCustom.lsl, GpuTopologyInterpolate.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/renderer/Ribbon.h"
#include <algorithm>

namespace liberafx::gpu_work {
namespace gpu_work_detail {

enum TopologyKernel : std::uint32_t { TrailKernel, NeighborsKernel, SeedKernel, RelaxKernel, CountKernel, BuildKernel, ArgsKernel };
static_assert(TrailKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_TRAIL} && NeighborsKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_NEIGHBORS} &&
    SeedKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_SEED} && RelaxKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_RELAX} &&
    CountKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_COUNT} && BuildKernel == std::uint32_t{LIBERA_TOPOLOGY_KERNEL_BUILD});

// Those of GpuTopologyJoined.shader.json (#524): the ones that ask which particles may be neighbours.
constexpr auto joinedKernel(std::uint32_t kernel) noexcept -> std::uint32_t
{
    return kernel == NeighborsKernel ? 0u : kernel == RelaxKernel ? 1u : kernel == CountKernel ? 2u : kernel == BuildKernel ? 3u : kLbUnbound;
}

// GpuTopology.shader.json has the constants of a CPU ribbon's frame.
using TopologyConstants = LiberaTopologyComputeConstants;
static_assert(sizeof(TopologyConstants) == 128 && offsetof(TopologyConstants, uv) == 64);

struct CustomTopologyConstants {
    std::uint32_t capacity, pointCapacity, segmentCapacity, outputStride;
    std::uint32_t layout[4];
    std::uint32_t uvMode, inputCount;
    float widthScale, filterLength;
    float time, padding[3];
    float uv[4], tint[4];
    float inputs[kLbTopologyInputs][4];
    float pointRows[3][4];
    std::uint32_t particleLayout, end[3];
};
static_assert(offsetof(CustomTopologyConstants, uv) == 64 && offsetof(CustomTopologyConstants, inputs) == 96);

struct InterpolateConstants {
    std::uint32_t builtCapacity, pointCapacity, pieces, curve, planes, valueRows;
    float filterLength;
    std::uint32_t padding;
};
static_assert(sizeof(InterpolateConstants) == 32);

struct TopologyRenderConstants {
    std::uint32_t pointCapacity, outputStride;
    float time;
    std::uint32_t qualityTier;
    float view[4][4], projection[4];
    float finishTime, finishProgress;
    std::uint32_t curvePieces, valueRows;
    float clock[4];
    float normalizedAge;
    std::uint32_t padding[3];
};
struct TopologySurfaceConstants {
    float simToHost[4][4]; // for row vectors
    float camera[4], up[4];
    std::uint32_t facing, planes, curvePieces, segmentCapacity;
    float widthToHost;
    std::uint32_t maxVertices, padding[2];
};
static_assert(sizeof(TopologyRenderConstants) == 144 && sizeof(TopologySurfaceConstants) == 128);

enum : std::uint32_t { TrailRule = 1, SpatialRule = 3, ShortestPathRule = 4, PropagationRule = 5, CustomRule = 7 };

// The Rule constant: rule, metric, falloff, aggregate, include self, identify and this relax pass (Build: how many there were).
auto packedRule(const TopologyInput& input, std::uint32_t pass) noexcept -> std::uint32_t
{
    return input.rule | input.metric << 8 | input.falloff << 10 | input.aggregate << 12 | (input.includeSelf ? 1u : 0u) << 14 |
        (input.links ? 1u : 0u) << 15 | pass << 16;
}

// The registers of a program for so many threads; 0: there is no program, or it needs more than an effect may hold.
template <typename Program>
auto registersOf(const Program& input, std::uint32_t threads) noexcept -> std::uint32_t
{
    auto registers = input.registers;
    if (registers == 0)
    {
        if (input.packetSize < 64) return 0;
        std::memcpy(&registers, input.packet + 16, sizeof registers);
    }
    return std::uint64_t{threads} * registers * 4 > kLbEffectMemoryBytes ? 0 : registers;
}

template <typename Program>
auto programOf(Builder& builder, const Program& input, Module module, std::uint32_t slot) -> std::uint32_t
{
    if (input.program != kLbUnbound) return given(builder, input.program, module, slot);
    const auto program = made(builder, 16, input.packetSize / 16, module, slot);
    builder.resources[program].dataOffset = append(builder.data, input.packet, input.packetSize);
    builder.resources[program].dataSize = input.packetSize;
    return program;
}

auto neighbourRule(std::uint32_t rule) noexcept -> bool { return rule >= SpatialRule && rule <= PropagationRule; }

auto planesOf(const TopologyInput& input) noexcept -> std::uint32_t { return input.crossRibbon ? 2u : 1u; }

// #225: what RibbonPointValues.lsl reads: a word for each lane of the value rows behind the first.
auto noPointValues(Builder& builder) -> std::uint32_t { return zeros(builder, 4, Module::Topology, 8); }

auto pointValueWords(Builder& builder, const TopologyInput& input) -> std::uint32_t
{
    if (input.valueRows < 2 || input.pointValueCount == 0) return noPointValues(builder);
    auto words = std::vector<std::uint32_t>((input.valueRows - 1) * 4, gpu::kLbGpuPointValueNone);
    std::copy_n(input.pointValues, std::min<std::size_t>(input.pointValueCount, words.size()), words.begin());
    const auto count = static_cast<std::uint32_t>(words.size());
    const auto values = made(builder, 4, count, Module::Topology, 8);
    builder.resources[values].dataOffset = append(builder.data, words.data(), words.size() * 4);
    builder.resources[values].dataSize = count * 4;
    return values;
}

// #634: GpuStripPlaces.lsl. Zeros: Count writes only the slots that build something.
auto stripPlaces(Builder& builder, Module module, std::uint32_t slot, std::uint32_t capacity) -> std::uint32_t
{
    const auto places = made(builder, 4, stripPlaceWords(capacity), module, slot);
    builder.resources[places].clear = 1;
    return places;
}

void addCustom(Builder& builder, const TopologyInput& input, const TopologyBuffers& buffers, std::uint32_t pointValues)
{
    constexpr auto module = Module::TopologyCustom;
    const auto registers = customTopologyRegisters(input);
    const auto step = input.stage != TopologyStage::Frame;
    if (registers == 0 || buffers.ranks == kLbUnbound || buffers.outputs == kLbUnbound) return;
    const auto& custom = input.custom;
    auto constants = CustomTopologyConstants{input.capacity, input.builtCapacity, input.builtCapacity, custom.outputStride,
        // bit 0 wrap, bit 1 identify (#193: lane y of each point's third vector = its source slot), bits 2-4 the value rows (#341)
        {custom.linkTo, custom.width, custom.color, (custom.wrap ? 1u : 0u) | (input.links ? 2u : 0u) | input.valueRows << 2},
        input.uvMode, std::min(custom.inputCount, kLbTopologyInputs), input.width, input.filterLength, input.time, {}, {}, {}, {}, {}, input.particleLayout, {}};
    std::memcpy(constants.uv, input.uv, sizeof constants.uv);
    std::memcpy(constants.tint, input.tint, sizeof constants.tint);
    std::memcpy(constants.pointRows, input.pointRows, sizeof constants.pointRows);
    if (constants.inputCount) std::memcpy(constants.inputs, custom.inputs, constants.inputCount * sizeof constants.inputs[0]);
    const auto particles = given(builder, buffers.particles, module, 0);
    const auto program = programOf(builder, custom, module, 1);
    // Build reads no registers: a frame binds none.
    const auto values = step ? made(builder, 4, input.capacity * registers, module, 2) : kLbUnbound;
    const auto ranks = given(builder, buffers.ranks, module, 3), outputs = given(builder, buffers.outputs, module, 4);
    const auto points = given(builder, buffers.points, module, 5), segments = given(builder, buffers.segments, module, 6);
    const auto counters = given(builder, buffers.counters, module, 7), drawn = given(builder, buffers.drawn, module, 8);
    const auto builds = input.stage != TopologyStage::Step;
    const auto places = builds ? stripPlaces(builder, module, 10, input.capacity) : kLbUnbound;
    const auto bound = bind(builder, {particles, program, values, ranks, outputs, points, segments, counters, drawn, pointValues, places});
    const auto data = append(builder.data, &constants, sizeof constants);
    const auto pass = [&](std::uint32_t kernel) {
        addDispatch(builder, module, kernel, Stage::None, kernel, bound, data, sizeof constants, groupsFor(input.capacity));
    };
    if (step)
    {
        pass(0); // Rank
        pass(1); // Evaluate
    }
    if (!builds) return;
    pass(2); // Count
    pass(3); // Build
}

void addInterpolate(Builder& builder, const TopologyInput& input, const TopologyBuffers& buffers)
{
    constexpr auto module = Module::TopologyInterpolate;
    const auto constants = InterpolateConstants{input.builtCapacity, input.builtCapacity * input.subdivisions, input.subdivisions, input.curve,
        planesOf(input), input.valueRows, input.filterLength, 0};
    const auto builtPoints = given(builder, buffers.points, module, 0), builtSegments = given(builder, buffers.segments, module, 1);
    const auto builtCounters = given(builder, buffers.counters, module, 2), points = given(builder, buffers.drawnPoints, module, 3);
    const auto segments = given(builder, buffers.drawnSegments, module, 4), counters = given(builder, buffers.drawnCounters, module, 5);
    const auto bound = bind(builder, {builtPoints, builtSegments, builtCounters, points, segments, counters, given(builder, buffers.starts, module, 6)});
    const auto data = append(builder.data, &constants, sizeof constants);
    for (auto kernel = 0u; kernel < 4; ++kernel) // Begin, Place, Fill, Sides
        addDispatch(builder, module, kernel, Stage::None, kernel, bound, data, sizeof constants, kernel ? groupsFor(input.builtCapacity) : 1);
}

// The passes of GpuTopology.lsl: they share their bindings, and differ in the kernel and the Rule constant.
struct TopologyPasses {
    static constexpr auto module = Module::Topology;
    Builder& builder;
    TopologyConstants constants;
    std::uint32_t bound, step = 0;

    TopologyPasses(Builder& to, const TopologyConstants& values, const TopologyBuffers& buffers,
        std::uint32_t pointValues, bool builds) : builder(to), constants(values)
    {
        const std::uint32_t externals[8] = {buffers.particles, buffers.history, buffers.meta, buffers.points, buffers.segments, buffers.counters,
            buffers.pointRows, buffers.drawn};
        std::uint32_t slots[10];
        for (auto slot = 0u; slot < 8; ++slot) slots[slot] = given(builder, externals[slot], module, slot);
        slots[8] = pointValues;
        slots[9] = builds ? stripPlaces(builder, module, 9, values.capacity) : kLbUnbound;
        bound = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), slots, slots + 10);
    }

    void add(std::uint32_t kernel, std::uint32_t rule)
    {
        constants.rule = rule;
        // gpu-topology-joined has the same bindings and constants.
        const auto joined = neighbourRule(rule & 0xffu) && gpu::gpuTopologyJoins(constants.reset, constants.minDistance) ? joinedKernel(kernel) : kLbUnbound;
        addDispatch(builder, joined == kLbUnbound ? module : Module::TopologyJoined, joined == kLbUnbound ? kernel : joined, Stage::None, step++, bound, append(builder.data, &constants, sizeof constants), sizeof constants,
            kernel == ArgsKernel ? 1 : groupsFor(constants.capacity));
    }
};

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto topologySizes(const TopologyInput& input) noexcept -> TopologySizes
{
    const auto trail = input.rule == TrailRule, neighbours = neighbourRule(input.rule);
    const auto vectors = 3 + input.valueRows;
    auto sizes = TopologySizes{};
    // Trail: 3 vectors for each of a slot's points, then their value rows (#341). Neighbour rules: 16 vectors of slots and 2 colours.
    sizes.history = trail ? input.capacity * input.trailPoints * vectors : neighbours ? input.capacity * 18 : 1;
    sizes.meta = trail || neighbours ? input.capacity : 1;
    sizes.points = input.builtCapacity * vectors;
    sizes.segments = input.builtCapacity;
    // Shortest Path has the distance that each slot reached behind the 16 shared ones: what a pass reads, and what it writes.
    sizes.counters = input.rule == ShortestPathRule ? 16 + 2 * input.capacity : neighbours ? 16 : 8;
    if (input.subdivisions > 1)
    {
        sizes.drawnPoints = sizes.points * input.subdivisions;
        sizes.drawnSegments = sizes.segments * input.subdivisions;
        sizes.drawnCounters = 8;
        sizes.starts = input.builtCapacity;
    }
    if (customTopologyRegisters(input))
    {
        sizes.ranks = 2 * input.capacity + 1;
        sizes.outputs = input.capacity * input.custom.outputStride;
    }
    return sizes;
}

auto customTopologyRegisters(const TopologyInput& input) noexcept -> std::uint32_t
{
    return input.rule == CustomRule ? registersOf(input.custom, input.capacity) : 0;
}

void addTopology(Builder& builder, const TopologyInput& input, const TopologyBuffers& buffers)
{
    if (input.capacity == 0) return;
    const auto trail = input.rule == TrailRule, neighbours = neighbourRule(input.rule);
    const auto step = input.stage != TopologyStage::Frame;
    auto constants = TopologyConstants{input.capacity, 0, neighbours ? input.maxNeighbors : std::max(input.trailPoints, 1u), input.builtCapacity,
        input.builtCapacity, planesOf(input) | (input.loop ? 256u : 0u) | input.valueRows << 9, input.uvMode, neighbours ? input.joinGroup : input.reset, input.time, input.maxAge,
        input.minDistance, input.maxSegment, input.tailWidth, input.tailAlpha, input.width, input.particleLayout, {}, {},
        {input.center[0], input.center[1], input.center[2], input.maxLength}, {input.radius, input.maxDistance, input.blendWeight, input.filterLength}};
    std::memcpy(constants.uv, input.uv, sizeof constants.uv);
    std::memcpy(constants.tint, input.tint, sizeof constants.tint);
    const auto pointValues = pointValueWords(builder, input);
    if (input.rule == CustomRule) addCustom(builder, input, buffers, pointValues);
    const auto builds = input.stage != TopologyStage::Step;
    auto passes = TopologyPasses(builder, constants, buffers, pointValues, builds && input.rule != CustomRule);
    const auto rule = packedRule(input, 0);
    const auto relaxed = input.rule == ShortestPathRule ? shortestPathPasses(input.capacity) : input.rule == PropagationRule ? input.passes : 0;
    if (step && trail) passes.add(TrailKernel, rule);
    if (step && neighbours) passes.add(NeighborsKernel, rule);
    if (step && input.rule == ShortestPathRule) passes.add(SeedKernel, rule);
    if (step)
        for (auto pass = 0u; pass < relaxed; ++pass) passes.add(RelaxKernel, packedRule(input, pass));
    if (!builds) return; // the frame builds and draws
    if (input.rule != CustomRule)
        for (const auto kernel : {CountKernel, BuildKernel}) passes.add(kernel, packedRule(input, relaxed));
    if (input.subdivisions > 1) addInterpolate(builder, input, buffers);
    else passes.add(ArgsKernel, rule);
}

void addTopologyFrame(Builder& builder, const LiberaTopologyComputeFrame& frame, const TopologyBuffers& buffers)
{
    auto passes = TopologyPasses(builder, frame.constants, buffers, noPointValues(builder), true);
    for (auto index = 0u; index < frame.dispatchCount; ++index)
        for (auto repeat = 0u; repeat < frame.dispatches[index].repeat; ++repeat) passes.add(frame.dispatches[index].kernel, frame.dispatches[index].rule);
}

auto topologyRenders(const TopologyRenderInput& input) noexcept -> bool
{
    return input.pointCapacity != 0 && registersOf(input, input.pointCapacity) != 0;
}

void addTopologyRender(Builder& builder, const TopologyRenderInput& input, std::uint32_t points, std::uint32_t counters)
{
    if (!topologyRenders(input)) return;
    constexpr auto module = Module::TopologyRender;
    auto constants = TopologyRenderConstants{input.pointCapacity, input.outputStride, input.time, input.qualityTier, {}, {}, input.finishTime,
        input.finishProgress, input.curvePieces, input.valueRows, {}, input.clock[4], {}};
    std::memcpy(constants.clock, input.clock, sizeof constants.clock);
    std::memcpy(constants.view, input.view, sizeof constants.view);
    std::memcpy(constants.projection, input.projection, sizeof constants.projection);
    const auto rows = given(builder, points, module, 0), counted = given(builder, counters, module, 1);
    const auto program = programOf(builder, input, module, 2);
    const auto registers = made(builder, 4, input.pointCapacity * registersOf(input, input.pointCapacity), module, 3);
    const auto outputs = made(builder, 4, input.pointCapacity * input.outputStride, module, 4);
    // Not cleared: Measure and a program that writes every float of a row (gpu::payload refuses others) come before each read.
    const auto bound = bind(builder, {rows, counted, program, registers, outputs});
    const auto data = append(builder.data, &constants, sizeof constants);
    for (auto kernel = 0u; kernel < 3; ++kernel) // Measure, Evaluate, Frame
        addDispatch(builder, module, kernel, Stage::None, kernel, bound, data, sizeof constants, groupsFor(input.pointCapacity));
}

auto addTopologySurface(Builder& builder, const TopologySurfaceInput& input, std::uint32_t points, std::uint32_t segments, std::uint32_t counters)
    -> SurfaceResources
{
    if (input.maxVertices == 0) return {};
    constexpr auto module = Module::TopologySurface;
    auto constants = TopologySurfaceConstants{{}, {}, {input.up[0], input.up[1], input.up[2], 0}, input.facing, input.crossRibbon ? 2u : 1u,
        input.curvePieces, input.segmentCapacity, input.widthToHost, input.maxVertices, {}};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) constants.simToHost[row][column] = input.simToHost[column][row];
    std::memcpy(constants.camera, input.camera, sizeof constants.camera);
    const auto rows = given(builder, points, module, 0), joined = given(builder, segments, module, 1), counted = given(builder, counters, module, 2);
    const auto drawArgs = made(builder, 4, 4, module, 3), vertices = made(builder, 64, input.maxVertices, module, 4);
    addStep(builder, module, 0, Stage::None, {rows, joined, counted, drawArgs, vertices}, constants, input.maxVertices / 6);
    return {vertices, drawArgs};
}

auto topologyInput(const gpu_payload::TopologyDraw& from, std::uint32_t capacity) noexcept -> TopologyInput
{
    auto out = TopologyInput{};
    out.capacity = capacity;
    out.builtCapacity = from.builtCapacity(capacity);
    out.rule = static_cast<std::uint32_t>(from.rule);
    out.metric = from.metric;
    out.falloff = from.falloff;
    out.aggregate = from.aggregate;
    out.passes = from.passes;
    out.includeSelf = from.includeSelf ? 1u : 0u;
    out.links = from.links;
    out.trailPoints = from.trailPoints;
    out.maxNeighbors = from.maxNeighbors;
    out.subdivisions = from.subdivisions;
    out.curve = from.curve;
    out.crossRibbon = from.crossRibbon ? 1u : 0u;
    out.loop = from.loop ? 1u : 0u;
    out.valueRows = from.valueRows;
    out.uvMode = from.uvMode;
    out.maxAge = from.maxAge;
    out.minDistance = from.minDistance;
    out.joinGroup = from.joinGroup;
    out.maxSegment = from.maxSegment;
    out.maxLength = from.maxLength;
    out.tailWidth = from.tailWidth;
    out.tailAlpha = from.tailAlpha;
    out.width = from.width;
    out.radius = from.radius;
    out.maxDistance = from.maxDistance;
    out.blendWeight = from.blendWeight;
    out.filterLength = from.filterLength;
    std::copy(from.uv.begin(), from.uv.end(), out.uv);
    std::copy(from.tint.begin(), from.tint.end(), out.tint);
    std::copy(from.center.begin(), from.center.end(), out.center);
    out.pointValues = from.pointValues.data();
    out.pointValueCount = static_cast<std::uint32_t>(from.pointValues.size());
    if (!from.custom) return out;
    const auto& custom = *from.custom;
    out.custom.packet = custom.packet.data();
    out.custom.packetSize = static_cast<std::uint32_t>(custom.packet.size());
    out.custom.registers = custom.registers;
    out.custom.outputStride = custom.stride;
    out.custom.linkTo = custom.linkTo;
    out.custom.width = custom.width;
    out.custom.color = custom.color;
    out.custom.wrap = custom.wrap ? 1u : 0u;
    out.custom.inputCount = static_cast<std::uint32_t>(custom.inputs.size());
    out.custom.inputs = custom.inputs.empty() ? nullptr : custom.inputs.front().data();
    return out;
}

} // namespace liberafx::gpu_work
