// #574 (docs/design/shared-plugin-code.md §2.1): the work list of a renderer's sort. Which kernels run, in which order, with which groups and
// constants, and that every binding names a resource of the list. What the kernels do is checked in the engines (gpu-particle-sort.json).
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace work = liberafx::gpu_work;

namespace {

auto word(const work::List& list, const work::Dispatch& dispatch, std::uint32_t index) -> std::uint32_t
{
    auto value = std::uint32_t{};
    std::memcpy(&value, list.data + dispatch.constants + index * 4, 4);
    return value;
}

void checkList(const work::List& list)
{
    LIBERAFX_CHECK(list.structSize == sizeof(work::List));
    for (auto index = 0u; index < list.dispatchCount; ++index)
    {
        const auto& dispatch = list.dispatches[index];
        LIBERAFX_CHECK(dispatch.stage == static_cast<std::uint32_t>(work::Stage::Sort) && dispatch.step == index);
        LIBERAFX_CHECK(dispatch.constantsSize == 80 && dispatch.constants + dispatch.constantsSize <= list.dataSize);
        LIBERAFX_CHECK(dispatch.bindings + 6 <= list.bindingCount);
        for (auto slot = 0u; slot < 6; ++slot)
        {
            const auto resource = list.bindings[dispatch.bindings + slot];
            LIBERAFX_CHECK(resource == work::kLbUnbound || resource < list.resourceCount);
        }
    }
}

} // namespace

int main()
{
    auto builder = work::Builder{};
    auto input = work::SortInput{};
    input.count = 200;
    input.particleBase = 1024;
    input.particleLayout = 77;
    input.outputStride = 9;
    input.positionSlot = 2;
    input.mode = 1;
    const float view[16] = {1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7, 0, 0, 0, 1};
    std::memcpy(input.view, view, sizeof view);

    // Exact: Keys, then log2(256) * (log2(256) + 1) / 2 steps, k = 2 to 256 and j = k / 2 to 1.
    auto keys = work::addParticleSort(builder, input, 0, 1);
    auto list = builder.view();
    checkList(list);
    LIBERAFX_CHECK(work::sortTableSize(200) == 256 && work::sortTableSize(256) == 256);
    LIBERAFX_CHECK(list.resources[keys].count == 256 && list.resources[keys].stride == 8);
    LIBERAFX_CHECK(list.dispatchCount == 37 && list.resourceCount == 3 && list.dispatches[0].kernel == 0);
    LIBERAFX_CHECK(word(list, list.dispatches[0], 0) == 200 && word(list, list.dispatches[0], 1) == 1024 && word(list, list.dispatches[0], 2) == 77);
    LIBERAFX_CHECK(word(list, list.dispatches[0], 4) == 9 && word(list, list.dispatches[0], 7) == 256);
    auto index = 1u;
    for (auto k = 2u; k <= 256; k <<= 1)
        for (auto j = k >> 1; j > 0; j >>= 1, ++index)
        {
            const auto& dispatch = list.dispatches[index];
            LIBERAFX_CHECK(dispatch.kernel == 1 && dispatch.groups[0] == 4 && word(list, dispatch, 8) == j && word(list, dispatch, 9) == k);
        }

    // Cells or Buckets: Clear, Digits, Offsets, Bases, Scatter. The list before is gone.
    auto plan = std::vector<std::uint32_t>(work::kLbSortPlanWords);
    plan[0] = 1;
    plan[1] = 64;
    input.count = 1000; // 4 blocks of 256: (64 + 1) * (4 + 2) words
    input.plan = plan.data();
    builder.reset();
    keys = work::addParticleSort(builder, input, 0, 1);
    list = builder.view();
    checkList(list);
    LIBERAFX_CHECK(list.dispatchCount == 5 && list.resourceCount == 6);
    const std::uint32_t groups[] = {16, 16, 2, 1, 16};
    for (auto at = 0u; at < 5; ++at)
        LIBERAFX_CHECK(list.dispatches[at].kernel == at + 2 && list.dispatches[at].groups[0] == groups[at] && word(list, list.dispatches[at], 8) == 4);
    const auto& planned = list.resources[list.bindings[list.dispatches[0].bindings + 3]];
    LIBERAFX_CHECK(planned.dataSize == plan.size() * 4 && std::memcmp(list.data + planned.dataOffset, plan.data(), planned.dataSize) == 0);
    LIBERAFX_CHECK(list.resources[list.bindings[list.dispatches[0].bindings + 5]].count == 390);
    // The same method from the view and the box, as an engine gives them: camera (5, 6, 7), forward +Z, 4 cells an axis.
    input.plan = nullptr;
    input.method = 1;
    input.resolution = 4;
    input.boxExtent[0] = input.boxExtent[1] = input.boxExtent[2] = 2;
    builder.reset();
    LIBERAFX_CHECK(work::addParticleSort(builder, input, 0, 1) != work::kLbUnbound && builder.view().dispatchCount == 56); // no box: exact
    input.hasBox = 1;
    builder.reset();
    work::addParticleSort(builder, input, 0, 1);
    list = builder.view();
    checkList(list);
    LIBERAFX_CHECK(list.dispatchCount == 5);
    auto camera = std::vector<float>(8);
    std::memcpy(camera.data(), list.data + list.dispatches[0].constants + 48, 32);
    LIBERAFX_CHECK(camera == (std::vector<float>{5, 6, 7, 0, 0, 0, 1, 0}));
    const auto& made = list.resources[list.bindings[list.dispatches[0].bindings + 3]];
    double wide[16];
    for (auto at = 0; at < 16; ++at) wide[at] = view[at];
    auto expected = liberafx::GpuParticleSortPlan{};
    LIBERAFX_CHECK(liberafx::particleSortPlan({liberafx::ParticleSortMode::ViewDepth, liberafx::ParticleSortMethod::Cells, 4}, wide,
        input.boxCenter, input.boxExtent, expected) == liberafx::Result::Ok);
    std::uint32_t words[work::kLbSortPlanWords];
    work::sortPlanWords(expected, words);
    LIBERAFX_CHECK(words[1] == 64 && std::memcmp(list.data + made.dataOffset, words, sizeof words) == 0);

    // Nothing to sort.
    input.mode = 0;
    builder.reset();
    LIBERAFX_CHECK(work::addParticleSort(builder, input, 0, 1) == work::kLbUnbound && builder.view().dispatchCount == 0);
    input.mode = 1;
    input.count = 1;
    LIBERAFX_CHECK(work::addParticleSort(builder, input, 0, 1) == work::kLbUnbound && builder.view().resourceCount == 0);

    // Material parameters: three blocks from channel 20, so block 1 is World Offset (24) and block 2 World Direction (28). The constants
    // themselves are checked in MaterialParameterConstantsTests.
    liberafx::draw::MaterialParameterBlock blocks[] = {{-5, {1, 2, 3, 4}}, {8, {}}, {-1, {9, 9, 9, 9}}};
    const float rows[9] = {0, 100, 0, 0, 0, 100, -100, 0, 0};
    auto pass = liberafx::draw::MaterialParameterPass{};
    pass.blocks = blocks;
    pass.blockCount = 3;
    pass.firstChannel = 20;
    pass.capacity = 100;
    pass.outputStride = 12;
    pass.parts = 3;
    pass.ordered = true;
    pass.effectToHost = rows;
    pass.effectToHostStride = 3;
    auto constants = liberafx::draw::MaterialParameterConstants{};
    LIBERAFX_CHECK(liberafx::draw::materialParameterConstants(pass, constants));
    builder.reset();
    const auto channels = work::addInstanceParameters(builder, pass, 0, 1);
    list = builder.view();
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.resourceCount == 3 && list.bindingCount == 3 && list.bindings[2] == channels);
    LIBERAFX_CHECK(list.resources[0].external == 0 && list.resources[1].external == 1);
    LIBERAFX_CHECK(list.resources[channels].stride == 16 && list.resources[channels].count == 900);
    LIBERAFX_CHECK(list.dispatches[0].kernel == 1 && list.dispatches[0].groups[0] == 5 && list.dispatches[0].constantsSize == 752);
    LIBERAFX_CHECK(std::memcmp(list.data + list.dispatches[0].constants, &constants, sizeof constants) == 0);
    // Only constants (their offset ~0 has every bit), or a Vertex Animation: the plain kernel. No blocks: nothing.
    blocks[1].offset = -1;
    builder.reset();
    work::addInstanceParameters(builder, pass, 0, 1);
    LIBERAFX_CHECK(builder.view().dispatches[0].kernel == 0);
    blocks[0].offset = 5;
    pass.animation = 0;
    builder.reset();
    work::addInstanceParameters(builder, pass, 0, 1);
    LIBERAFX_CHECK(builder.view().dispatches[0].kernel == 0);
    pass.blockCount = 0;
    builder.reset();
    LIBERAFX_CHECK(work::addInstanceParameters(builder, pass, 0, 1) == work::kLbUnbound && builder.view().dispatchCount == 0);
    std::puts("GPU work lists: ok");
    return 0;
}
