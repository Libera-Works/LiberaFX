#include "liberafx/engine/Gpu/LbGpuWork.h"

#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <initializer_list>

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

template <typename T>
auto append(std::vector<std::uint8_t>& data, const T* values, std::size_t bytes) -> std::uint32_t
{
    const auto offset = data.size();
    data.resize(offset + bytes);
    std::memcpy(data.data() + offset, values, bytes);
    return static_cast<std::uint32_t>(offset);
}

auto resource(Builder& builder, const Resource& value) -> std::uint32_t
{
    builder.resources.push_back(value);
    return static_cast<std::uint32_t>(builder.resources.size() - 1);
}

auto groupsFor(std::uint32_t threads) noexcept -> std::uint32_t { return (std::max(threads, 1u) + 63u) / 64u; }

auto given(Builder& builder, std::uint32_t external, Module module, std::uint32_t slot) -> std::uint32_t
{
    auto value = Resource{};
    value.external = external;
    value.module = static_cast<std::uint32_t>(module);
    value.slot = slot;
    return resource(builder, value);
}

auto made(Builder& builder, std::uint32_t stride, std::uint32_t count, Module module, std::uint32_t slot) -> std::uint32_t
{
    auto value = Resource{};
    value.stride = stride;
    value.count = count;
    value.module = static_cast<std::uint32_t>(module);
    value.slot = slot;
    return resource(builder, value);
}

// The one dispatch of a step whose kernels run 64 threads a group, one thread an instance.
template <typename Constants>
void addStep(Builder& builder, Module module, std::uint32_t kernel, Stage stage, std::initializer_list<std::uint32_t> bindings,
    const Constants& constants, std::uint32_t instances)
{
    auto item = Dispatch{};
    item.module = static_cast<std::uint32_t>(module);
    item.kernel = kernel;
    item.stage = static_cast<std::uint32_t>(stage);
    item.bindings = static_cast<std::uint32_t>(builder.bindings.size());
    builder.bindings.insert(builder.bindings.end(), bindings);
    item.constants = append(builder.data, &constants, sizeof constants);
    item.constantsSize = sizeof constants;
    item.groups[0] = groupsFor(instances);
    builder.dispatches.push_back(item);
}

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void Builder::reset() noexcept
{
    resources.clear();
    bindings.clear();
    dispatches.clear();
    data.clear();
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
    auto particleResource = Resource{}, outputResource = Resource{}, keyResource = Resource{};
    particleResource.external = particles;
    outputResource.external = outputs;
    outputResource.slot = Outputs;
    keyResource.stride = 8;
    keyResource.count = size;
    keyResource.slot = Keys;
    const auto keys = resource(builder, keyResource);
    std::uint32_t bound[kLbSortSlots] = {resource(builder, particleResource), resource(builder, outputResource), keys, kLbUnbound, kLbUnbound, kLbUnbound};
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

auto addInstanceParameters(Builder& builder, const draw::MaterialParameterPass& pass, std::uint32_t outputs, std::uint32_t order) -> std::uint32_t
{
    auto constants = draw::MaterialParameterConstants{}; // GpuInstanceParameters.shader.json
    if (!draw::materialParameterConstants(pass, constants)) return kLbUnbound;
    auto world = false;
    for (auto block = 0u; block < constants.blocks; ++block)
        world = world || (constants.offsets[block] != 0xffffffffu && (constants.offsets[block] & draw::kLbWorldPortBit) != 0);
    const auto instances = pass.capacity * pass.parts;
    const auto outputResource = given(builder, outputs, Module::InstanceParameters, 0), orderResource = given(builder, order, Module::InstanceParameters, 1);
    const auto channels = made(builder, 16, instances * constants.blocks, Module::InstanceParameters, 2);
    addStep(builder, Module::InstanceParameters, world ? 1 : 0, Stage::InstanceParameters, {outputResource, orderResource, channels}, constants, instances);
    return channels;
}

} // namespace liberafx::gpu_work
