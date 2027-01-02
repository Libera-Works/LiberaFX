// #574 (docs/design/shared-plugin-code.md §2.1): the work list of a renderer's sort. Which kernels run, in which order, with which groups and
// constants, and that every binding names a resource of the list. What the kernels do is checked in the engines (gpu-particle-sort.json).
#include "../TestCheck.h"
#include "WorkListSlots.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/renderer/Procedural.h"
#include "liberafx/renderer/Ribbon.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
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
    auto list = liberafx::test::checkedSlots(builder.view());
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
    list = liberafx::test::checkedSlots(builder.view());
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
    list = liberafx::test::checkedSlots(builder.view());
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
    list = liberafx::test::checkedSlots(builder.view());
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

    // Instances of a sprite with two parts, without a timeline, and of a model.
    auto drawn = work::InstancesInput{};
    drawn.count = 65;
    drawn.particleBase = 512;
    drawn.outputStride = 14;
    drawn.sorted = 1;
    drawn.position = 0;
    drawn.right = 3;
    drawn.up = 6;
    drawn.color = 9;
    drawn.size = 12;
    drawn.scale = 13;
    drawn.parts = 2;
    drawn.frameBlend = 1;
    drawn.rows[5][3] = 7;
    const auto whole = [&](std::vector<std::int32_t> expectedWords, std::size_t bytes) {
        const auto& item = list.dispatches[0];
        auto lastRow = 0.0f;
        std::memcpy(&lastRow, list.data + item.constants + bytes - 4, 4);
        return item.constantsSize == bytes && lastRow == 7
            && std::memcmp(list.data + item.constants, expectedWords.data(), expectedWords.size() * 4) == 0;
    };
    builder.reset();
    const auto sprite = work::addSpriteInstances(builder, drawn, {0, 1, 2, 3});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == 7 && list.dispatches[0].groups[0] == 3);
    LIBERAFX_CHECK(whole({65, 14, 512, 0, 0, 3, 6, 0, 12, 9, 0, 0, 2, 1, 0, 1}, 160));
    LIBERAFX_CHECK(list.bindings[4] == sprite.channels && list.bindings[6] == sprite.drawnSlots);
    LIBERAFX_CHECK(list.resources[sprite.channels].count == 520 && list.resources[sprite.drawnSlots].count == 130);
    LIBERAFX_CHECK(list.resources[list.bindings[2]].dataSize == 16 && list.resources[list.bindings[3]].external == 3
        && list.resources[list.bindings[5]].external == 2);
    builder.reset();
    work::addSpriteInstances(builder, drawn, {0, 1, 2, 3, 4});
    LIBERAFX_CHECK(builder.view().resources[builder.view().bindings[2]].external == 4);
    builder.reset();
    work::addModelInstances(builder, drawn, {0, 1, 2, 3});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == 4 && list.dispatches[0].groups[0] == 2);
    LIBERAFX_CHECK(whole({65, 14, 512, 0, 0, 3, 6, -1, 13, 9, 1, 0}, 144));

    // Groups written on the GPU: a resource of the list, not a binding; the groups stay the full number. Without them: none.
    LIBERAFX_CHECK(list.dispatches[0].indirect == work::kLbUnbound);
    const auto indirectOf = [&] {
        list = liberafx::test::checkedSlots(builder.view());
        const auto& dispatch = list.dispatches[0];
        return list.dispatchCount == 1 && dispatch.indirect < list.resourceCount && list.resources[dispatch.indirect].external == 9 &&
            dispatch.indirectOffset == 12 && dispatch.groups[0] != 0;
    };
    builder.reset();
    work::addModelInstances(builder, drawn, {0, 1, 2, 3}, {9, 12});
    LIBERAFX_CHECK(indirectOf() && list.bindingCount == 4 && list.dispatches[0].groups[0] == 2);
    builder.reset();
    work::addSpriteInstances(builder, drawn, {0, 1, 2, 3}, {9, 12});
    LIBERAFX_CHECK(indirectOf() && list.bindingCount == 7);
    pass.blockCount = 3;
    builder.reset();
    LIBERAFX_CHECK(work::addInstanceParameters(builder, pass, 0, 1, {9, 12}) != work::kLbUnbound && indirectOf() && list.bindingCount == 3);

    // A Render Graph with 6 registers and 14 outputs, alone and as a batch.
    auto packet = std::vector<std::uint8_t>(64);
    packet[16] = 6;
    auto graph = work::RenderGraphInput{};
    graph.count = 100;
    graph.particleBase = 512;
    graph.particleLayout = 77;
    graph.outputStride = 14;
    graph.positionSlot = 2;
    graph.qualityTier = 3;
    graph.packet = packet.data();
    graph.packetSize = packet.size();
    graph.time = 1.5f;
    graph.finishProgress = 0.25f;
    for (auto index = 0; index < 5; ++index) graph.clock[index] = 20.0f + static_cast<float>(index); // #562
    graph.view[15] = 8;
    graph.draw[15] = 9;
    graph.projection[3] = 0.1f;
    const auto wordAt = [&](std::uint32_t at) { return word(list, list.dispatches[0], at); };
    const auto floatAt = [&](std::uint32_t at) {
        auto value = 0.0f;
        std::memcpy(&value, list.data + list.dispatches[0].constants + at * 4, 4);
        return value;
    };
    builder.reset();
    const auto rowsOut = work::addRenderGraph(builder, graph, {0, 1});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == 4 && list.bindings[3] == rowsOut && list.dispatches[0].groups[0] == 2);
    LIBERAFX_CHECK(list.resources[rowsOut].count == 1400 && list.resources[rowsOut].clear == 0 && list.resources[list.bindings[2]].count == 600);
    LIBERAFX_CHECK(list.resources[list.bindings[1]].external == 1);
    LIBERAFX_CHECK(list.dispatches[0].constantsSize == 208 && wordAt(0) == 100 && wordAt(1) == 14 && floatAt(2) == 1.5f && floatAt(3) == 1);
    LIBERAFX_CHECK(floatAt(19) == 8 && floatAt(35) == 9 && wordAt(36) == 3 && wordAt(37) == 512 && floatAt(39) == 0.25f);
    LIBERAFX_CHECK(floatAt(43) == 0.1f && wordAt(44) == 77);
    LIBERAFX_CHECK(floatAt(48) == 20 && floatAt(49) == 21 && floatAt(50) == 22 && floatAt(51) == 23 && floatAt(45) == 24);
    builder.reset();
    work::addRenderGraph(builder, graph, {0, 1, 3, 4});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.bindingCount == 6 && list.resources[list.bindings[4]].external == 3 && list.resources[list.bindings[5]].external == 4);
    LIBERAFX_CHECK(list.dispatches[0].constantsSize == 48 && floatAt(7) == 0.1f && wordAt(8) == 2 && wordAt(9) == 77);
    builder.reset();
    packet[16] = 0;
    LIBERAFX_CHECK(work::addRenderGraph(builder, graph, {0, 1}) == work::kLbUnbound);
    packet[18] = 255; // too many registers
    LIBERAFX_CHECK(work::addRenderGraph(builder, graph, {0, 1}) == work::kLbUnbound && builder.view().resourceCount == 0);

    // Point Sets: Count, Scan, Write, one after another, with Source as the shaders read it. The regions: gpu-point-set tests.
    const auto source = [&](std::vector<std::uint32_t> expected) {
        return list.dispatches[0].constantsSize == expected.size() * 4 && std::memcmp(list.data + list.dispatches[0].constants, expected.data(), expected.size() * 4) == 0;
    };
    auto fromParticles = work::PointSetParticlesInput{};
    fromParticles.slots = 8200; // 129 chunks
    fromParticles.points = 8000;
    fromParticles.events = 3;
    fromParticles.particleLayout = 67;
    builder.reset();
    work::addPointSetParticles(builder, fromParticles, {2, 1, 0});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 3 && list.bindingCount == 3 && source({8200, 8000, 129, 3, 196, 0, 0, 0}));
    LIBERAFX_CHECK(list.resources[list.bindings[0]].external == 2 && list.resources[list.bindings[2]].external == 0);
    for (auto at = 0u; at < 3; ++at)
        LIBERAFX_CHECK(list.dispatches[at].kernel == at && list.dispatches[at].step == at && list.dispatches[at].groups[0] == (at == 1 ? 1u : 3u));
    auto fromTopology = work::PointSetTopologyInput{};
    fromTopology.slots = 100;
    fromTopology.points = 90;
    fromTopology.primitives = 80;
    builder.reset();
    work::addPointSetTopology(builder, fromTopology, {0, 1, 2, 3, 4});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 3 && list.bindingCount == 5 && source({100, 90, 80, 2}) && list.dispatches[2].groups[0] == 1);
    builder.reset();
    work::addPointSetInstall(builder, 7, 130, 0, 1);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == 2 && source({7, 130, 0, 0}) && list.dispatches[0].groups[0] == 3);

    // The box of a draw: six words that start as zeros, and the constants behind each other as in *.shader.json.
    const auto last = [&](std::size_t bytes) {
        auto value = 0.0f;
        std::memcpy(&value, list.data + list.dispatches[0].constants + bytes - 4, 4);
        return list.dispatches[0].constantsSize == bytes ? value : -1.0f;
    };
    auto instances = work::DrawBoxInput{};
    instances.instances = 65;
    instances.meshExtent[2] = 3;
    instances.toBox[2][3] = 11;
    builder.reset();
    auto box = work::addDrawBox(builder, instances, 0);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == 2 && list.bindings[1] == box && list.dispatches[0].groups[0] == 2);
    LIBERAFX_CHECK(list.resources[box].count == 6 && list.resources[box].clear == 1 && word(list, list.dispatches[0], 0) == 65 && last(96) == 11);
    auto extent = 0.0f;
    std::memcpy(&extent, list.data + list.dispatches[0].constants + 40, 4);
    LIBERAFX_CHECK(extent == 3);
    auto strips = work::StripBoxInput{};
    strips.segments = 64;
    strips.halfWidth = 0.5f;
    strips.toBox[2][3] = 12;
    builder.reset();
    box = work::addStripBox(builder, strips, {0, 1, 2});
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.bindingCount == 4 && list.bindings[3] == box && list.dispatches[0].groups[0] == 1 && last(64) == 12);
    LIBERAFX_CHECK(word(list, list.dispatches[0], 0) == 64 && word(list, list.dispatches[0], 1) == 0x3f000000u);
    builder.reset();
    LIBERAFX_CHECK(work::addDrawBox(builder, {}, 0) == work::kLbUnbound && work::addStripBox(builder, {}, {}) == work::kLbUnbound);

    // A Constraint of 2 substeps and 3 iterations with shapes: 6 Solve passes that read them, then Finish, which does not.
    auto settings = work::ConstraintSettings{};
    settings.tetherLength = 1.25f;
    settings.iterations = 3;
    settings.substeps = 2;
    settings.idOffset = 21;
    settings.compliance = 0.25f;
    settings.shapeCount = 1;
    auto step = work::ConstraintStep{};
    step.capacity = 100;
    step.spawnTotal = 57;
    step.spawnCount = 7;
    step.constraint = 1;
    step.breakEvents = 200;
    step.deltaTime = 0.5f;
    auto kept = work::ConstraintBuffers{0, 2, 3, 4, 5, 6, 7};
    const auto number = [&](const work::Dispatch& dispatch, std::uint32_t index) {
        auto value = 0.0f;
        std::memcpy(&value, list.data + dispatch.constants + index * 4, 4);
        return value;
    };
    const auto external = [&](const work::Dispatch& dispatch, std::uint32_t slot) { return list.resources[list.bindings[dispatch.bindings + slot]].external; };
    builder.reset();
    work::addConstraintSolve(builder, settings, step, kept);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 7);
    for (auto at = 0u; at < 7; ++at)
    {
        const auto& dispatch = list.dispatches[at];
        LIBERAFX_CHECK(dispatch.kernel == (at < 6 ? 1u : 2u) && dispatch.step == at && dispatch.groups[0] == 2 && dispatch.constantsSize == 128);
        LIBERAFX_CHECK(word(list, dispatch, 9) == at && external(dispatch, 3) == (at < 6 ? 7u : 4u) && external(dispatch, 6) == 6);
        LIBERAFX_CHECK(word(list, dispatch, 0) == 100 && word(list, dispatch, 1) == 57 && word(list, dispatch, 2) == 21);
        LIBERAFX_CHECK(word(list, dispatch, 7) == work::kLbUnbound && word(list, dispatch, 10) == 3 && word(list, dispatch, 11) == 2);
        LIBERAFX_CHECK(number(dispatch, 15) == 0.5f && number(dispatch, 16) == 0.25f && number(dispatch, 17) == 0.25f && number(dispatch, 21) == 1.5f);
        LIBERAFX_CHECK(word(list, dispatch, 22) == 1 && word(list, dispatch, 25) == 200 && word(list, dispatch, 26) == 51 && word(list, dispatch, 27) == 1 &&
            number(dispatch, 29) == 1.25f);
    }
    // Its links: Reset, one Gather for each topology with that topology's buffers, Link. No time passes in them.
    const work::ConstraintGather gathers[] = {{8, 9, 10, 640, 700, 0}, {11, 12, 13, 1, 2, 1}};
    builder.reset();
    work::addConstraintLinks(builder, settings, step, kept, gathers, 2);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 4 && list.dispatches[0].kernel == 3 && list.dispatches[1].kernel == 4 && list.dispatches[2].kernel == 4 &&
        list.dispatches[3].kernel == 5);
    LIBERAFX_CHECK(external(list.dispatches[1], 3) == 8 && external(list.dispatches[2], 5) == 13 && external(list.dispatches[3], 3) == 4);
    LIBERAFX_CHECK(list.dispatches[1].groups[0] == 10 && list.dispatches[2].groups[0] == 1 && list.dispatches[3].groups[0] == 2);
    LIBERAFX_CHECK(word(list, list.dispatches[1], 13) == 640 && word(list, list.dispatches[1], 14) == 700 && word(list, list.dispatches[2], 12) == 1);
    LIBERAFX_CHECK(word(list, list.dispatches[3], 12) == 0 && word(list, list.dispatches[3], 13) == 0 && number(list.dispatches[3], 15) == 0);
    builder.reset();
    work::addConstraintBegin(builder, settings, step, kept);
    LIBERAFX_CHECK(builder.view().dispatchCount == 1 && builder.view().dispatches[0].kernel == 0);
    step.capacity = 0;
    builder.reset();
    work::addConstraintBegin(builder, settings, step, kept);
    work::addConstraintLinks(builder, settings, step, kept, gathers, 2);
    work::addConstraintSolve(builder, settings, step, kept);
    LIBERAFX_CHECK(builder.view().dispatchCount == 0);
    LIBERAFX_CHECK(work::constraintSpawnTotal(10, 10, 5, 100) == 15 && work::constraintSpawnTotal(10, 20, 5, 100) == 25 && work::constraintSpawnTotal(9, 0, 1, 0) == 9);

    // Fields: a table of cells the caller keeps; a grid that the list makes, cleared and then gathered into with the same constants.
    builder.reset();
    work::addFieldReduce(builder, {sizeof(work::FieldReduceInput), 100, 512, 0.5f}, 0, 1);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 1 && list.dispatches[0].groups[0] == 2 && word(list, list.dispatches[0], 0) == 100 &&
        word(list, list.dispatches[0], 1) == 512 && number(list.dispatches[0], 2) == 0.5f && external(list.dispatches[0], 1) == 1);
    auto gather = work::FieldGatherInput{};
    gather.particles = 65;
    gather.words = 129;
    gather.channel = 2;
    gather.particleLayout = 70;
    gather.customOffset = 13;
    gather.customWidth = 3;
    gather.dims[0] = 2;
    gather.dims[1] = 3;
    gather.dims[2] = 5;
    gather.cell = 0.25f;
    gather.gridRows[2][3] = 7;
    builder.reset();
    const auto grid = work::addFieldGather(builder, gather, 0);
    list = liberafx::test::checkedSlots(builder.view());
    LIBERAFX_CHECK(list.dispatchCount == 2 && list.resources[grid].count == 129 && list.resources[grid].stride == 4);
    for (auto at = 0u; at < 2; ++at)
    {
        const auto& dispatch = list.dispatches[at];
        LIBERAFX_CHECK(dispatch.kernel == at && dispatch.step == at && dispatch.groups[0] == 3 - at && list.bindings[dispatch.bindings + 1] == grid);
        LIBERAFX_CHECK(number(dispatch, 11) == 7 && word(list, dispatch, 12) == 2 && word(list, dispatch, 15) == 30 && word(list, dispatch, 16) == 65);
        LIBERAFX_CHECK(word(list, dispatch, 17) == 2 && word(list, dispatch, 20) == 13 && word(list, dispatch, 21) == 3 && word(list, dispatch, 23) == 70);
        LIBERAFX_CHECK(number(dispatch, 24) == 0.25f);
    }
    {
        // Strips. Shortest Path: Neighbors, Seed, a Relax for each link that a way can have (#650) with the pass in the rule, Count, Build, Args.
        auto strip = work::TopologyInput{};
        strip.capacity = 100;
        strip.builtCapacity = 200;
        strip.rule = 4;
        strip.metric = 1;
        strip.includeSelf = 1;
        strip.links = 2;
        strip.maxNeighbors = 5;
        strip.loop = 1;
        strip.valueRows = 2;
        strip.time = 1.5f;
        strip.maxLength = 9;
        strip.radius = 0.5f;
        strip.pointRows[2][3] = 11;
        const auto joins = work::TopologyBuffers{0, 1, 2, 3, 4, 5, 6, 7};
        const auto kernels = [&](std::uint32_t module) {
            auto text = std::string{};
            for (auto at = 0u; at < list.dispatchCount; ++at)
                if (list.dispatches[at].module == module) text += static_cast<char>('0' + list.dispatches[at].kernel);
            return text;
        };
        constexpr auto topology = static_cast<std::uint32_t>(work::Module::Topology), custom = static_cast<std::uint32_t>(work::Module::TopologyCustom);
        constexpr auto interpolate = static_cast<std::uint32_t>(work::Module::TopologyInterpolate);
        builder.reset();
        work::addTopology(builder, strip, joins);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(topology) == "12" + std::string(99, '3') + "456" && list.dispatchCount == 104);
        LIBERAFX_CHECK(work::shortestPathPasses(1) == 1 && work::shortestPathPasses(5000) == work::kLbMostPathLinks);
        {
            // #225: no lanes: their list is one word of zero.
            const auto* bound = list.bindings + list.dispatches[0].bindings;
            LIBERAFX_CHECK(list.resources[bound[8]].external == work::kLbUnbound && list.resources[bound[8]].count == 1);
        }
        LIBERAFX_CHECK(word(list, list.dispatches[0], 1) == (4u | 1u << 8 | 1u << 14 | 1u << 15));
        LIBERAFX_CHECK(word(list, list.dispatches[4], 1) == (4u | 1u << 8 | 1u << 14 | 1u << 15 | 2u << 16));
        LIBERAFX_CHECK(list.dispatches[102].groups[0] == 2 && list.dispatches[103].groups[0] == 1 && list.dispatches[102].constantsSize == 128);
        {
            // #634: Count hands Build what each slot builds: the same buffer, of zeros before; 100 slots, then 7 pairs above them.
            const auto placesOf = [&](std::uint32_t at) { return list.bindings[list.dispatches[at].bindings + 9]; };
            LIBERAFX_CHECK(placesOf(101) == placesOf(102) && list.resources[placesOf(101)].clear == 1);
            LIBERAFX_CHECK(list.resources[placesOf(101)].count == 114 && list.resources[placesOf(101)].stride == 4);
            LIBERAFX_CHECK(work::stripPlaceWords(16) == 16 && work::stripPlaceWords(17) == 21 && work::stripPlaceWords(65536) == 65536 + 2 * (4096 + 256 + 16));
        }
        LIBERAFX_CHECK(word(list, list.dispatches[5], 2) == 5 && word(list, list.dispatches[5], 3) == 200 && word(list, list.dispatches[5], 5) == (1u | 256u | 2u << 9));
        LIBERAFX_CHECK(number(list.dispatches[5], 8) == 1.5f && number(list.dispatches[5], 27) == 9 && number(list.dispatches[5], 28) == 0.5f);
        LIBERAFX_CHECK(external(list.dispatches[5], 0) == 0 && external(list.dispatches[5], 1) == 3 && external(list.dispatches[5], 6) == 2 && external(list.dispatches[5], 7) == 1);
        {
            // #524: Min Distance and the Join Group are constants of the rules that look for neighbours, in the word that a Trail has for its reset.
            LIBERAFX_CHECK(word(list, list.dispatches[0], 7) == 0);
            auto grouped = strip;
            grouped.minDistance = 0.25f;
            grouped.joinGroup = liberafx::gpu::gpuJoinGroup(1, 14, 1);
            auto other = work::Builder{};
            work::addTopology(other, grouped, joins);
            const auto asked = other.view();
            LIBERAFX_CHECK(asked.dispatchCount == 104 && word(asked, asked.dispatches[0], 7) == (14u | 1u << 16 | 1u << 18) && word(asked, asked.dispatches[0], 10) == 0x3e800000u); // 0.25
            // Only such a topology has kernels of gpu-topology-joined: Neighbors, each Relax, Count and Build. Seed and Args ask for no neighbours.
            constexpr auto joined = static_cast<std::uint32_t>(work::Module::TopologyJoined);
            LIBERAFX_CHECK(kernels(joined).empty());
            const auto modules = [&](float nearest, std::uint32_t group, std::uint32_t rule) {
                auto input = strip;
                input.minDistance = nearest;
                input.joinGroup = group;
                input.rule = rule;
                input.passes = 2;
                other.reset();
                work::addTopology(other, input, joins);
                auto text = std::string{};
                const auto made = other.view();
                for (auto at = 0u; at < made.dispatchCount; ++at)
                {
                    const auto& entry = made.dispatches[at];
                    if (text.size() > 8 && at + 3 < made.dispatchCount) continue; // the passes between
                    LIBERAFX_CHECK(entry.module == joined || entry.module == topology);
                    text += static_cast<char>((entry.module == joined ? 'a' : '0') + entry.kernel);
                }
                return text;
            };
            LIBERAFX_CHECK(modules(0.25f, 0, 3) == "acd6" && modules(0, grouped.joinGroup, 3) == "acd6" && modules(0, 0, 3) == "1456");
            LIBERAFX_CHECK(modules(0.25f, 0, 5) == "abbcd6" && modules(0, 0, 5) == "133456");
            LIBERAFX_CHECK(modules(0.25f, 0, 4) == "a2bbbbbbbcd6" && modules(0, 0, 4) == "123333333456");
            LIBERAFX_CHECK(modules(0.25f, 0, 1) == "0456" && modules(0.25f, 0, 0) == "456"); // a Trail's Min Distance is another thing
            // A CPU topology on compute: the same choice from its frame.
            auto frame = LiberaTopologyComputeFrame{};
            const LiberaTopologyComputeDispatch steps[]{{LIBERA_TOPOLOGY_KERNEL_NEIGHBORS, 3, 1, 0}, {LIBERA_TOPOLOGY_KERNEL_COUNT, 3, 1, 0}, {LIBERA_TOPOLOGY_KERNEL_BUILD, 3, 1, 0}};
            frame.constants.capacity = 100;
            frame.dispatches = steps;
            frame.dispatchCount = 3;
            for (const auto nearest : {0.0f, 0.25f})
            {
                frame.constants.minDistance = nearest;
                other.reset();
                work::addTopologyFrame(other, frame, joins);
                const auto made = other.view();
                LIBERAFX_CHECK(made.dispatchCount == 3 && made.dispatches[0].module == (nearest > 0 ? joined : topology) && made.dispatches[0].kernel == (nearest > 0 ? 0u : 1u));
            }
        }
        auto sizes = work::topologySizes(strip);
        LIBERAFX_CHECK(sizes.history == 1800 && sizes.meta == 100 && sizes.points == 1000 && sizes.segments == 200 && sizes.counters == 216 && sizes.starts == 0 && sizes.ranks == 0);
        {
            // A word a lane, whole rows.
            const std::uint32_t lanes[] = {9, 14 | 2 << 16, 12, 13, 12};
            auto valued = strip;
            valued.valueRows = 3;
            valued.pointValues = lanes;
            valued.pointValueCount = 5;
            builder.reset();
            work::addTopology(builder, valued, joins);
            list = liberafx::test::checkedSlots(builder.view());
            const auto& values = list.resources[list.bindings[list.dispatches[0].bindings + 8]];
            auto words = std::array<std::uint32_t, 8>{};
            LIBERAFX_CHECK(values.count == 8 && values.stride == 4 && values.dataSize == sizeof words);
            std::memcpy(words.data(), list.data + values.dataOffset, sizeof words);
            LIBERAFX_CHECK((words == std::array<std::uint32_t, 8>{9, 14 | 2 << 16, 12, 13, 12, 65535, 65535, 65535}));
        }
        // #277: a step joins, a frame builds.
        strip.stage = work::TopologyStage::Step;
        builder.reset();
        work::addTopology(builder, strip, joins);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(topology) == "12" + std::string(99, '3'));
        LIBERAFX_CHECK(list.bindings[list.dispatches[0].bindings + 9] == work::kLbUnbound);
        strip.stage = work::TopologyStage::Frame;
        builder.reset();
        work::addTopology(builder, strip, joins);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(topology) == "456");
        // Trail with Interpolate: the drawn set is made of the built one, and has the arguments.
        strip.stage = work::TopologyStage::All;
        strip.rule = 1;
        strip.trailPoints = 7;
        strip.subdivisions = 4;
        auto drawn = joins;
        drawn.drawnPoints = 8;
        drawn.drawnSegments = 9;
        drawn.drawnCounters = 10;
        drawn.starts = 11;
        builder.reset();
        work::addTopology(builder, strip, drawn);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(topology) == "045" && kernels(interpolate) == "0123" && list.dispatchCount == 7);
        LIBERAFX_CHECK(list.dispatches[3].groups[0] == 1 && list.dispatches[4].groups[0] == 4 && word(list, list.dispatches[4], 1) == 800);
        LIBERAFX_CHECK(external(list.dispatches[4], 0) == 5 && external(list.dispatches[4], 5) == 10 && external(list.dispatches[4], 6) == 11);
        sizes = work::topologySizes(strip);
        LIBERAFX_CHECK(sizes.history == 3500 && sizes.counters == 8 && sizes.drawnPoints == 4000 && sizes.drawnSegments == 800 && sizes.starts == 200);
        // A rule graph: Rank, Evaluate, Count and Build of its own, then Args. A frame reads the step's ranks and has no registers.
        std::uint8_t packet[64] = {};
        packet[16] = 3; // registers
        const float inputs[8] = {0, 0, 0, 0, 0, 0, 0, 6};
        strip.rule = 7;
        strip.subdivisions = 1;
        strip.custom = {packet, sizeof packet, 6, 1, 2, 3, 1, 2, inputs};
        auto ranked = joins;
        ranked.ranks = 12;
        ranked.outputs = 13;
        builder.reset();
        work::addTopology(builder, strip, ranked);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(custom) == "0123" && kernels(topology) == "6" && external(list.dispatches[0], 3) == 12);
        LIBERAFX_CHECK(list.resources[list.bindings[list.dispatches[0].bindings + 2]].count == 300 && list.resources[list.bindings[list.dispatches[0].bindings + 1]].count == 4);
        LIBERAFX_CHECK(word(list, list.dispatches[0], 3) == 6 && word(list, list.dispatches[0], 7) == (1u | 2u | 2u << 2) && word(list, list.dispatches[0], 9) == 2);
        LIBERAFX_CHECK(number(list.dispatches[0], 24 + 7) == 6 && number(list.dispatches[0], 24 + 128 + 11) == 11);
        sizes = work::topologySizes(strip);
        LIBERAFX_CHECK(sizes.ranks == 201 && sizes.outputs == 600);
        strip.stage = work::TopologyStage::Frame;
        builder.reset();
        work::addTopology(builder, strip, ranked);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(custom) == "23" && list.bindings[list.dispatches[0].bindings + 2] == work::kLbUnbound);
        builder.reset();
        work::addTopology(builder, strip, joins); // no step has run yet
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(custom).empty() && kernels(topology) == "6");
        // A CPU ribbon's frame: its own dispatches and rules.
        const LiberaTopologyComputeDispatch steps[] = {{1, 77, 1, 0}, {3, 78, 2, 0}, {5, 79, 1, 0}};
        auto ribbon = LiberaTopologyComputeFrame{};
        ribbon.constants.capacity = 65;
        ribbon.constants.time = 2.5f;
        ribbon.dispatches = steps;
        ribbon.dispatchCount = 3;
        builder.reset();
        work::addTopologyFrame(builder, ribbon, {0, 0, 1, 2, 3, 4, 5, 6});
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(kernels(topology) == "1335" && word(list, list.dispatches[2], 1) == 78 && list.dispatches[2].groups[0] == 2 && number(list.dispatches[3], 8) == 2.5f);
    }
    {
        // A ribbon for one camera: its Render Graph on a copy of the points, then triangles.
        std::uint8_t graph[64] = {};
        graph[16] = 5;
        auto ribbon = work::TopologyRenderInput{};
        ribbon.pointCapacity = 130;
        ribbon.outputStride = 12;
        ribbon.qualityTier = 2;
        ribbon.curvePieces = 4;
        ribbon.valueRows = 5;
        ribbon.packet = graph;
        LIBERAFX_CHECK(!work::topologyRenders(ribbon));
        ribbon.packetSize = sizeof graph;
        ribbon.time = 1.5f;
        ribbon.finishProgress = 0.5f;
        for (auto index = 0; index < 5; ++index) ribbon.clock[index] = 20.0f + static_cast<float>(index); // #562
        ribbon.view[3][2] = 8;
        ribbon.projection[1] = 9;
        LIBERAFX_CHECK(work::topologyRenders(ribbon));
        builder.reset();
        work::addTopologyRender(builder, ribbon, 0, 1);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 3 && list.dispatches[2].kernel == 2 && list.dispatches[2].groups[0] == 3 && list.dispatches[2].constantsSize == 144);
        const auto& frame = list.dispatches[2];
        LIBERAFX_CHECK(word(list, frame, 0) == 130 && word(list, frame, 1) == 12 && number(frame, 2) == 1.5f && word(list, frame, 3) == 2 && number(frame, 4 + 14) == 8);
        LIBERAFX_CHECK(number(frame, 21) == 9 && number(frame, 25) == 0.5f && word(list, frame, 26) == 4 && word(list, frame, 27) == 5);
        LIBERAFX_CHECK(number(frame, 28) == 20 && number(frame, 29) == 21 && number(frame, 30) == 22 && number(frame, 31) == 23 && number(frame, 32) == 24);
        LIBERAFX_CHECK(list.resources[list.bindings[frame.bindings + 3]].count == 650 && list.resources[list.bindings[frame.bindings + 4]].clear == 0);
        auto surface = work::TopologySurfaceInput{};
        surface.crossRibbon = 1;
        surface.segmentCapacity = 77;
        surface.maxVertices = 600;
        surface.widthToHost = 3;
        surface.simToHost[0][3] = 12;
        surface.up[1] = 1;
        surface.camera[3] = 1;
        builder.reset();
        const auto triangles = work::addTopologySurface(builder, surface, 0, 1, 2);
        list = liberafx::test::checkedSlots(builder.view());
        const auto& expand = list.dispatches[0];
        LIBERAFX_CHECK(list.dispatchCount == 1 && expand.groups[0] == 2 && list.resources[triangles.vertices].count == 600 && list.resources[triangles.vertices].stride == 64);
        LIBERAFX_CHECK(list.bindings[expand.bindings + 3] == triangles.drawArgs && number(expand, 12) == 12 && number(expand, 19) == 1 && number(expand, 21) == 1);
        LIBERAFX_CHECK(word(list, expand, 25) == 2 && word(list, expand, 27) == 77 && number(expand, 28) == 3 && word(list, expand, 29) == 600);
    }
    {
        auto balls = work::MetaballInput{};
        balls.count = 100;
        balls.particleBase = 7;
        balls.outputStride = 12;
        balls.colorSlot = 9;
        balls.maxGridResolution = 200;
        balls.maxVertices = 300;
        balls.isoLevel = 0.5f;
        balls.rows[2][3] = 4;
        builder.reset();
        const auto surface = work::addMetaballs(builder, balls, {0, 1, 2});
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 7 && list.resources[surface.vertices].count == 300 && list.resources[surface.drawArgs].count == 4);
        const auto& march = list.dispatches[5];
        LIBERAFX_CHECK(march.kernel == 5 && march.groups[0] == 24 && march.groups[1] == 24 && march.groups[2] == 24);
        LIBERAFX_CHECK(list.dispatches[1].groups[0] == 2 && list.dispatches[3].groups[0] == 96 * 96 * 96 / 64 && list.dispatches[6].groups[2] == 1);
        LIBERAFX_CHECK(word(list, march, 1) == 12 && word(list, march, 2) == 7 && word(list, march, 7) == 9 && number(march, 8) == 0.5f);
        LIBERAFX_CHECK(word(list, march, 10) == 96 && word(list, march, 11) == 300 && number(march, 23) == 4);
        LIBERAFX_CHECK(list.dispatches[1].kernel == 1 && list.dispatches[4].kernel == 4 && word(list, march, 24) == 0);
        // #489: shapes have their own two kernels in the same seven steps. The core of an Iso Level of .5 is sqrt(1 - cbrt(.5)).
        balls.shapeSlot = 9;
        builder.reset();
        work::addMetaballs(builder, balls, {0, 1, 2});
        list = liberafx::test::checkedSlots(builder.view());
        const std::uint32_t kernels[] = {0, 7, 2, 3, 8, 5, 6};
        LIBERAFX_CHECK(list.dispatchCount == 7);
        for (auto step = 0u; step < 7; ++step) LIBERAFX_CHECK(list.dispatches[step].kernel == kernels[step]);
        LIBERAFX_CHECK(word(list, list.dispatches[4], 24) == 9 && std::abs(number(list.dispatches[4], 25) - 0.4542f) < 1e-4f);
        balls.count = 0;
        builder.reset();
        LIBERAFX_CHECK(work::addMetaballs(builder, balls, {0, 1, 2}).vertices == work::kLbUnbound && builder.view().dispatchCount == 0);
    }
    {
        auto blend = work::ParticleBlendInput{};
        blend.capacity = 65;
        blend.particleBase = 640;
        blend.alpha = 1.5f;
        builder.reset();
        work::addParticleBlend(builder, blend, 0, 1, 2);
        list = liberafx::test::checkedSlots(builder.view());
        const auto& mix = list.dispatches[0];
        LIBERAFX_CHECK(list.dispatchCount == 1 && mix.groups[0] == 2 && list.resources[list.bindings[mix.bindings + 2]].external == 2);
        LIBERAFX_CHECK(word(list, mix, 0) == 65 && number(mix, 1) == 1 && word(list, mix, 2) == 640);
    }
    {
        // #295: 5000 slots are 157 words, in two blocks; a sorted draw needs no order of its own.
        auto drawnLive = work::LiveInstancesInput{};
        drawnLive.capacity = 5000;
        drawnLive.particleBase = 640;
        drawnLive.parts = 0;
        builder.reset();
        work::addLiveInstances(builder, drawnLive, {0, 1, 2});
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 4 && list.bindingCount == 4 && list.dispatches[0].groups[0] == 3 && list.dispatches[1].groups[0] == 1);
        LIBERAFX_CHECK(list.dispatches[1].kernel == 1 && list.dispatches[2].kernel == 2 && list.dispatches[3].kernel == 3);
        LIBERAFX_CHECK(list.dispatches[2].step == list.dispatches[3].step && list.dispatches[1].step != list.dispatches[2].step);
        LIBERAFX_CHECK(word(list, list.dispatches[3], 0) == 5000 && word(list, list.dispatches[3], 1) == 640 && word(list, list.dispatches[3], 2) == 1);
        LIBERAFX_CHECK(list.resources[list.bindings[1]].count == 159 && list.resources[list.bindings[3]].external == 2);
        drawnLive.capacity = 4096;
        drawnLive.sorted = 1;
        builder.reset();
        work::addLiveInstances(builder, drawnLive, {0, 1, 2});
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 2 && list.dispatches[1].kernel == 2 && list.dispatches[0].groups[0] == 2);
        drawnLive.capacity = 0;
        builder.reset();
        work::addLiveInstances(builder, drawnLive, {0, 1, 2});
        LIBERAFX_CHECK(builder.view().dispatchCount == 0);
    }
    {
        auto far = work::ReachInput{};
        far.instances = 200;
        far.particles = 50;
        far.outputStride = 14;
        far.boxMax[2] = 3;
        far.meshExtent[0] = 5;
        builder.reset();
        LIBERAFX_CHECK(work::addReach(builder, far, 0, work::kLbUnbound) != work::kLbUnbound && builder.view().dispatchCount == 1);
        builder.reset();
        const auto reach = work::addReach(builder, far, 0, 1);
        list = liberafx::test::checkedSlots(builder.view());
        const auto& measure = list.dispatches[0];
        const auto& world = list.dispatches[1];
        LIBERAFX_CHECK(list.dispatchCount == 2 && list.resources[reach].count == 2 && list.resources[reach].clear == 1 && world.kernel == 1);
        LIBERAFX_CHECK(measure.groups[0] == 4 && word(list, measure, 0) == 200 && number(measure, 10) == 3 && number(measure, 16) == 5);
        LIBERAFX_CHECK(world.groups[0] == 1 && word(list, world, 0) == 50 && word(list, world, 1) == 14);
        const std::uint32_t none[2] = {}, some[2] = {0x40000001u, 0x3f800000u}; // 2 and 1
        LIBERAFX_CHECK(work::reachOf(none) == -1 && work::reachOf(some) == 3);
    }
    // ---- #631: the models that mirror their mesh ----
    {
        auto models = work::MirroredModelsInput{};
        models.instances = 200;
        const auto looks = [&](std::uint32_t turn) {
            models.turn = turn;
            builder.reset();
            return work::addMirroredModels(builder, models, 0, 1) != work::kLbUnbound;
        };
        LIBERAFX_CHECK(looks(0) && looks(work::kLbMirrorLookTurns - 1) && looks(work::kLbMirrorLookTurns) && looks(3 * work::kLbMirrorLookTurns));
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 1 && list.dispatches[0].kernel == 0 && list.dispatches[0].groups[0] == 4 && list.bindings[1] == work::kLbUnbound);
        LIBERAFX_CHECK(!looks(work::kLbMirrorLookTurns + 1) && !looks(2 * work::kLbMirrorLookTurns - 1) && builder.view().dispatchCount == 0);
        models.split = 1; // in every list, whatever the turn is
        models.firstRow = -1;
        builder.reset();
        const auto seen = work::addMirroredModels(builder, models, 0, 1, {2, 12});
        list = liberafx::test::checkedSlots(builder.view());
        const auto& split = list.dispatches[0];
        LIBERAFX_CHECK(list.dispatchCount == 1 && split.kernel == 1 && word(list, split, 0) == 200 && number(split, 1) == -1);
        LIBERAFX_CHECK(list.resources[list.bindings[split.bindings + 1]].external == 1 && list.resources[split.indirect].external == 2 && split.indirectOffset == 12);
        LIBERAFX_CHECK(list.bindings[split.bindings + 2] == seen && list.resources[seen].count == 1 && list.resources[seen].clear == 1);
        models.instances = 0;
        builder.reset();
        LIBERAFX_CHECK(work::addMirroredModels(builder, models, 0, 1) == work::kLbUnbound && builder.view().dispatchCount == 0);
    }
    // ---- A step of particle systems ----
    {
        auto step = work::ParticleStepInput{};
        step.capacity = 200;
        step.particleBase = 400;
        step.spawnStart = 398; // of the ring: 198, so it wraps
        step.spawnCount = 5;
        step.spawnTotal = 398;
        step.emitterSeed = 9;
        step.emitterPosition[1] = 6;
        step.emitterRows[3][2] = 7;
        float mappings[liberafx::gpu::kLbGpuFieldMappingRowCount * 4] = {};
        mappings[111] = 3;
        step.fieldMappings = mappings;
        auto buffers = work::ParticleStepBuffers{0, 2, 3, 4, 5, 6};
        const auto bound = [&](const work::Dispatch& dispatch, std::uint32_t slot) -> const work::Resource&
        { return list.resources[list.bindings[dispatch.bindings + slot]]; };

        builder.reset();
        work::addParticleStep(builder, step, buffers);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 2);
        const auto& spawn = list.dispatches[0];
        const auto& update = list.dispatches[1];
        LIBERAFX_CHECK(spawn.kernel == 0 && spawn.constantsSize == 128 && spawn.groups[0] == 1 && update.groups[0] == 4 && spawn.step < update.step);
        for (const auto* dispatch : {&spawn, &update}) // #437: both know the births
            LIBERAFX_CHECK(word(list, *dispatch, 0) == 200 && word(list, *dispatch, 1) == 198 && word(list, *dispatch, 2) == 5 &&
                word(list, *dispatch, 6) == 398 && word(list, *dispatch, 11) == 400 && number(*dispatch, 13) == 6 && number(*dispatch, 30) == 7);
        LIBERAFX_CHECK(word(list, spawn, 8) == 0xffffffffu && word(list, update, 8) == 0); // #309: one thread a spawn
        LIBERAFX_CHECK(bound(spawn, 2).external == 4 && bound(update, 2).external == 5);
        LIBERAFX_CHECK(bound(spawn, 4).clear == 1 && bound(spawn, 4).stride == 16 && bound(spawn, 4).count == 4 && bound(spawn, 9).count == 16);
        LIBERAFX_CHECK(list.bindings[spawn.bindings + 7] == work::kLbUnbound);
        LIBERAFX_CHECK(bound(spawn, 8).kind == work::kLbTexture && bound(spawn, 8).external == 6);
        auto last = 0.0f;
        std::memcpy(&last, list.data + bound(update, 5).dataOffset + 111 * 4, 4);
        LIBERAFX_CHECK(bound(update, 5).dataSize == 28 * 16 && last == 3);

        // No births: Update alone. Tests may ask for one thread a slot.
        step.spawnCount = 0;
        builder.reset();
        work::addParticleStep(builder, step, buffers);
        LIBERAFX_CHECK(builder.view().dispatchCount == 1 && word(builder.view(), builder.view().dispatches[0], 1) == 198); // the place of a particle follows from it

        // #562 Read Particle By ID: what each packet reads of the others is kept before the births, in the first of two parts.
        for (const auto part : {work::ParticleStepPart::All, work::ParticleStepPart::Spawn, work::ParticleStepPart::Update})
        {
            step.remembers = 3;
            builder.reset();
            work::addParticleStep(builder, step, buffers, part);
            list = liberafx::test::checkedSlots(builder.view());
            const auto kept = part == work::ParticleStepPart::Update ? 0u : 2u;
            LIBERAFX_CHECK(list.dispatchCount == kept + (part == work::ParticleStepPart::Spawn ? 0u : 1u));
            for (auto index = 0u; index < list.dispatchCount; ++index)
            {
                const auto& dispatch = list.dispatches[index];
                LIBERAFX_CHECK(word(list, dispatch, 9) == (index < kept ? 1u : 0u) && dispatch.groups[0] == 4);
                LIBERAFX_CHECK(bound(dispatch, 2).external == (index == 0 && kept != 0 ? 4u : 5u) && bound(dispatch, 1).external == 2);
                LIBERAFX_CHECK(index < kept || kept == 0 || list.dispatches[0].step < dispatch.step);
            }
            step.remembers = 0;
        }
        step.spawnCount = 900; // more than the ring has
        step.spawnPerSlot = 1;
        builder.reset();
        work::addParticleStep(builder, step, buffers);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(word(list, list.dispatches[0], 2) == 200 && word(list, list.dispatches[0], 8) == 0 && list.dispatches[0].groups[0] == 4);

        // In two parts, for the constraint solver; the first one alone clears.
        step.spawnPerSlot = 0;
        step.clearEvents = 1;
        buffers.events = 10;
        builder.reset();
        const auto first = work::addParticleStep(builder, step, buffers, work::ParticleStepPart::Spawn);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 1 && list.resources[first.events].clear == 1 && list.resources[first.events].external == 10);
        LIBERAFX_CHECK(list.resources[first.spawnState].clear == 1 && list.resources[first.fieldMappings].dataSize == 28 * 16);
        step.clearEvents = 0;
        buffers.spawnState = 11;
        buffers.fieldMappings = 12;
        builder.reset();
        work::addParticleStep(builder, step, buffers, work::ParticleStepPart::Update);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 1 && list.dataSize == 128 && bound(list.dispatches[0], 5).external == 12);
        for (auto index = 0u; index < list.resourceCount; ++index)
            LIBERAFX_CHECK(list.resources[index].external != work::kLbUnbound && list.resources[index].clear == 0);

        // #212: the GPU decides the births.
        step.spawnCount = 3;
        step.eventSpawn = 1;
        step.takeEvents = 1;
        builder.reset();
        work::addParticleStep(builder, step, buffers);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 3 && list.dispatches[0].kernel == 2 && list.dispatches[0].groups[0] == 1);
        LIBERAFX_CHECK(word(list, list.dispatches[0], 2) == (3u | 0x80000000u));
        LIBERAFX_CHECK(word(list, list.dispatches[1], 2) == 0xffffffffu && list.dispatches[1].groups[0] == 4 && word(list, list.dispatches[1], 8) == 0);
        LIBERAFX_CHECK(word(list, list.dispatches[2], 2) == 0xffffffffu);
        step.capacity = 0;
        builder.reset();
        work::addParticleStep(builder, step, buffers);
        LIBERAFX_CHECK(builder.view().dispatchCount == 0 && builder.view().resourceCount == 0);
    }
    {
        builder.reset();
        work::addEventsClear(builder, 7, 0);
        LIBERAFX_CHECK(builder.view().dispatchCount == 0);
        work::addEventsClear(builder, 7, 400);
        list = liberafx::test::checkedSlots(builder.view());
        const auto& zeros = list.dispatches[0];
        LIBERAFX_CHECK(list.dispatchCount == 1 && zeros.kernel == 1 && zeros.groups[0] == 7 && word(list, zeros, 0) == 200 && list.resourceCount == 1 &&
            list.resources[list.bindings[zeros.bindings + 4]].external == 7);
    }
    {
        // Slots 3 and 5 of a pool; slot 4 has no step.
        float mappings[liberafx::gpu::kLbGpuFieldMappingRowCount * 4] = {8};
        auto one = work::ParticleStepInput{}, two = work::ParticleStepInput{};
        one.spawnCount = 70;
        one.deltaTime = 0.5f;
        two.spawnStart = 130;
        two.spawnCount = 10;
        two.fieldMappings = mappings;
        const work::ParticleBatchMember members[] = {{3, &one}, {5, &two}};
        auto batch = work::ParticleBatchInput{};
        batch.capacity = 100;
        batch.registerWords = 12;
        batch.memberCount = 2;
        batch.members = members;
        const auto buffers = work::ParticleStepBuffers{0, work::kLbUnbound, 2, 3, 4, 5};
        builder.reset();
        work::addParticleBatch(builder, batch, buffers);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 2);
        const auto& spawn = list.dispatches[0];
        const auto& update = list.dispatches[1];
        LIBERAFX_CHECK(spawn.groups[0] == 2 && update.groups[0] == 5); // 80 births, 3 slots of 100
        LIBERAFX_CHECK(word(list, spawn, 1) == 3 && word(list, spawn, 2) == 0xfffffffeu && word(list, spawn, 11) == 300);
        LIBERAFX_CHECK(word(list, spawn, 8) == 0xffffffffu && word(list, update, 8) == 0);
        LIBERAFX_CHECK(list.resources[list.bindings[spawn.bindings + 1]].count == 3 * 100 * 12);
        const auto& rows = list.resources[list.bindings[update.bindings + 6]];
        const auto row = [&](std::uint32_t index) { auto value = std::uint32_t{}; std::memcpy(&value, list.data + rows.dataOffset + index * 4, 4); return value; };
        LIBERAFX_CHECK(rows.dataSize == 3 * 8 * 16 && row(1) == 70 && row(4) == 0x3f000000u && row(7) == 0x3f800000u);
        for (auto index = 32u; index < 60; ++index) LIBERAFX_CHECK(row(index) == 0); // not active
        LIBERAFX_CHECK(row(64) == 30 && row(65) == 10 && row(64 + 28) == 2 * liberafx::gpu::kLbGpuFieldMappingRowCount && row(64 + 29) == 70); // its mappings, its first thread
        const auto& maps = list.resources[list.bindings[update.bindings + 5]];
        auto value = 0.0f;
        std::memcpy(&value, list.data + maps.dataOffset + 56 * 16, 4);
        LIBERAFX_CHECK(maps.dataSize == 3 * 28 * 16 && value == 8);
    }
    {
        // Two cards behind three lights of the CPU; the card between them has no particles.
        work::LightRowsCard cards[3] = {{4, 65, 9, 0, 3, 7, 8}, {5, 0, 9}, {6, 10, 12, 1, 4, 8, 9}};
        cards[0].unitsPerMetre = 100;
        cards[0].toCamera[2][3] = 7;
        auto lights = work::LightRowsInput{};
        lights.cpuLights = 3;
        lights.room = 78;
        lights.cardCount = 3;
        lights.cards = cards;
        builder.reset();
        work::addLightRows(builder, lights, 0, 1);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 3 && list.dispatches[0].groups[0] == 2 && list.dispatches[1].groups[0] == 1 && list.dispatches[2].kernel == 1);
        LIBERAFX_CHECK(list.dispatches[0].step == 0 && list.dispatches[1].step == 1 && list.dispatches[2].step == 2); // they count in one buffer
        const auto& counts = list.resources[list.bindings[list.dispatches[0].bindings + 2]];
        LIBERAFX_CHECK(counts.external == 1 && counts.clear == 1 && counts.stride * counts.count == 48);
        LIBERAFX_CHECK(list.resources[list.bindings[list.dispatches[1].bindings]].external == 6 && list.bindings[list.dispatches[2].bindings] == work::kLbUnbound);
        const auto& first = list.dispatches[0];
        LIBERAFX_CHECK(number(first, 11) == 7 && word(list, first, 13) == 3 && word(list, first, 14) == 7 && word(list, first, 15) == 8);
        LIBERAFX_CHECK(word(list, first, 16) == 65 && word(list, first, 17) == 9 && word(list, first, 18) == 78 && word(list, first, 19) == 3);
        LIBERAFX_CHECK(number(first, 20) == 100 && number(first, 21) == 10000 && number(first, 22) == 20);
        LIBERAFX_CHECK(number(list.dispatches[1], 20) == 1 && number(list.dispatches[1], 22) == 0.2f); // each card its own units
        LIBERAFX_CHECK(word(list, list.dispatches[2], 18) == 78 && word(list, list.dispatches[2], 19) == 3);
        lights.cardCount = 0;
        builder.reset();
        work::addLightRows(builder, lights, 0, 1);
        LIBERAFX_CHECK(builder.view().dispatchCount == 0 && builder.view().resourceCount == 0);
    }
    {
        // The last band of a Procedural Texture: 20 lines are left of its 32.
        std::uint32_t textures[LIBERA_PIXEL_MAX_TEXTURES];
        for (auto& texture : textures) texture = 9;
        textures[1] = 5;
        auto band = work::ProceduralBandInput{};
        band.stepCount = 7;
        band.result = -3;
        band.resolution = 100;
        band.localTime = 1.5f;
        band.firstLine = 80;
        band.lines = 32;
        band.rows = 3;
        band.output = 4;
        band.textures = textures;
        builder.reset();
        work::addProceduralBand(builder, band);
        list = liberafx::test::checkedSlots(builder.view());
        LIBERAFX_CHECK(list.dispatchCount == 1 && list.bindingCount == LIBERA_PIXEL_MAX_TEXTURES + 3u);
        const auto& run = list.dispatches[0];
        LIBERAFX_CHECK(run.module == static_cast<std::uint32_t>(work::Module::Procedural) && run.kernel == 0 && run.constantsSize == 32);
        LIBERAFX_CHECK(run.groups[0] == 13 && run.groups[1] == 3 && run.groups[2] == 1);
        LIBERAFX_CHECK(word(list, run, 0) == 7 && word(list, run, 1) == static_cast<std::uint32_t>(-3) && word(list, run, 2) == 100 && number(run, 3) == 1.5f &&
            word(list, run, 4) == 80);
        const auto bound = [&](std::uint32_t slot) -> const work::Resource& { return list.resources[list.bindings[run.bindings + slot]]; };
        LIBERAFX_CHECK(bound(0).external == 3 && bound(0).kind == 0 && bound(1).external == 4 && bound(1).kind == work::kLbTexture);
        for (auto slot = 0u; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
            LIBERAFX_CHECK(bound(2 + slot).external == textures[slot] && bound(2 + slot).kind == work::kLbTexture);
        LIBERAFX_CHECK(list.bindings[run.bindings + 2 + LIBERA_PIXEL_MAX_TEXTURES] == work::kLbUnbound); // the sampler
        // A whole picture in bands has every line once.
        auto lines = 0u;
        for (band.firstLine = 0; band.firstLine < band.resolution; band.firstLine += band.lines)
        {
            builder.reset();
            work::addProceduralBand(builder, band);
            LIBERAFX_CHECK(builder.view().dispatchCount == 1);
            lines += builder.view().dispatches[0].groups[1] * 8;
        }
        LIBERAFX_CHECK(band.firstLine == 128 && lines == 3 * 32 + 8);
        builder.reset();
        work::addProceduralBand(builder, band); // past the end
        LIBERAFX_CHECK(builder.view().dispatchCount == 0 && builder.view().resourceCount == 0);
    }
    std::puts("GPU work lists: ok");
    return 0;
}
