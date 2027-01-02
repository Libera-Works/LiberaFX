// The work of a Fluid 3D as a list (docs/design/fluid-lists.md, #574; Fluid3D.lsl, Fluid3DSurfaceEvents.lsl, Fluid3DVolumeTexture.lsl, Fluid3DLight.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"
#include "../Fields/LbWorldFieldStamp.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::gpu_work {
namespace gpu_work_fluids_detail {
using namespace gpu_work_detail;
using gpu::Fluid3DField;
using gpu::Fluid3DPass;

// Fluid3D.shader.json: resources, kernels and constants in its order.
enum FluidSlot : std::uint32_t { Read0, Read1, Write0, Write1, Nodes, Cells, WorldFields };
enum FluidKernel : std::uint32_t { Clear, InitializeWater, AdvectVelocity, ApplyForces, Divergence, Jacobi, ProjectVelocity, AdvectState, Publish, Output,
    Collect, FieldGrid, FieldGridGpu, WaterSides, MoveWater, WaterNormal, SharpenWater, Fill };
struct Fluid3DStepConstants {
    gpu::Fluid3DConstants fluid;
    std::uint32_t cellSlots;
    float cellSize, threshold;
    std::uint32_t worldFieldWords;
};
static_assert(sizeof(Fluid3DStepConstants) == 304 && offsetof(Fluid3DStepConstants, cellSlots) == 288);

auto kernelOf(Fluid3DPass pass) noexcept -> std::uint32_t
{
    switch (pass)
    {
    case Fluid3DPass::Clear: return Clear;
    case Fluid3DPass::InitializeWater: return InitializeWater;
    case Fluid3DPass::AdvectVelocity: return AdvectVelocity;
    case Fluid3DPass::ApplyForces: return ApplyForces;
    case Fluid3DPass::Divergence: return Divergence;
    case Fluid3DPass::Jacobi: return Jacobi;
    case Fluid3DPass::ProjectVelocity: return ProjectVelocity;
    case Fluid3DPass::AdvectState: return AdvectState;
    case Fluid3DPass::Publish: return Publish;
    case Fluid3DPass::Output: return Output;
    case Fluid3DPass::FieldGrid: return FieldGrid;
    case Fluid3DPass::FieldGridGpu: return FieldGridGpu;
    case Fluid3DPass::WaterSides: return WaterSides;
    case Fluid3DPass::MoveWater: return MoveWater;
    case Fluid3DPass::WaterNormal: return WaterNormal;
    case Fluid3DPass::SharpenWater: return SharpenWater;
    case Fluid3DPass::Fill: return Fill;
    }
    return Clear;
}

auto groupsOf(std::uint32_t threads) noexcept -> std::uint32_t { return (threads + 3) / 4; } // every kernel runs 4 x 4 x 4 threads a group

// One fluid's part of a list.
struct Recorder final
{
    Builder& builder;
    const gpu::Fluid3DSettings& settings;
    std::uint32_t fields[kLbFluid3DFields]{}, nodes = kLbUnbound, world = kLbUnbound;

    auto field(Fluid3DField value) const noexcept -> std::uint32_t { return value == Fluid3DField::None ? kLbUnbound : fields[static_cast<std::size_t>(value)]; }

    // Each pass reads what the one before wrote, so each has a step of its own.
    void add(Module module, std::uint32_t kernel, std::uint32_t bindings, std::uint32_t constants, std::size_t size, std::uint32_t x, std::uint32_t y,
        std::uint32_t z)
    {
        const auto step = static_cast<std::uint32_t>(builder.dispatches.size());
        addDispatch(builder, module, kernel, Stage::None, step, bindings, constants, size, groupsOf(x));
        builder.dispatches.back().groups[1] = groupsOf(y);
        builder.dispatches.back().groups[2] = groupsOf(z);
    }

    void pass(const gpu::Fluid3DDispatch& dispatch, std::uint32_t constants, const std::uint32_t* threads = nullptr, std::uint32_t cells = kLbUnbound)
    {
        const auto collects = cells != kLbUnbound;
        const auto bound = bind(builder, {field(dispatch.read0), field(dispatch.read1), collects ? kLbUnbound : field(dispatch.write0), field(dispatch.write1),
            nodes, cells, world});
        const std::uint32_t whole[] = {settings.width, settings.height, settings.depth};
        if (!threads) threads = whole;
        add(Module::Fluid3D, collects ? std::uint32_t{Collect} : kernelOf(dispatch.pass), bound, constants, sizeof(Fluid3DStepConstants), threads[0], threads[1], threads[2]);
    }

    void readBack(std::uint32_t resource, std::uint32_t bytes, std::uint32_t tag)
    {
        builder.readbacks.push_back({static_cast<std::uint32_t>(builder.dispatches.size()), resource, bytes, tag});
    }

    // seconds 0 clears the records.
    void spray(Fluid3DWork& work, const Fluid3DStep& input, const std::array<float, 16>& domainToEffect, double seconds)
    {
        if (input.sprayCount == 0 || (seconds <= 0 && work.sprayed == 0)) return;
        const auto blocks = gpu::fluid3DEventBlocks(settings);
        for (auto index = std::uint32_t{}; index < input.sprayCount; ++index)
        {
            const auto& item = input.sprays[index];
            auto constants = gpu::Fluid3DEventConstants{};
            if (!gpu::makeFluid3DEvents(settings, item.events, domainToEffect, seconds, input.seed, work.steppedFrames, constants)) continue;
            const auto records = given(builder, item.records, Module::Fluid3DSurfaceEvents, 1);
            const auto bound = bind(builder, {field(Fluid3DField::Published), records});
            add(Module::Fluid3DSurfaceEvents, 0, bound, append(builder.data, &constants, sizeof constants), sizeof constants, blocks[0], blocks[1], blocks[2]);
        }
        work.sprayed = seconds > 0 ? 1 : 0;
        if (seconds > 0) ++work.steppedFrames;
    }
};

auto columnsOf(const float (&rows)[16]) noexcept -> std::array<float, 16>
{
    auto out = std::array<float, 16>{};
    for (auto row = std::size_t{}; row < 4; ++row)
        for (auto column = std::size_t{}; column < 4; ++column) out[column * 4 + row] = rows[row * 4 + column];
    return out;
}

} // namespace gpu_work_fluids_detail

using namespace gpu_work_fluids_detail;

auto fluid3DNeedsStep(std::uint64_t& shape, const gpu::Fluid3DSettings& settings, const std::uint32_t* words, std::size_t wordCount,
    const float (&domainToEffect)[16]) noexcept -> bool
{
    if (settings.still == 0) return true;
    auto stamp = settings.filledBy < 0 ? std::uint64_t{1} : world_field::stampOf(words, wordCount, settings.filledBy); // nothing fills it: empty, once
    if (stamp != 0)
        for (const auto value : domainToEffect)
        {
            auto word = std::uint32_t{};
            std::memcpy(&word, &value, sizeof word);
            stamp = world_field::stampWith(stamp, word);
        }
    if (stamp != 0 && stamp == shape) return false;
    shape = stamp;
    return true;
}

auto addFluid3DStep(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input) -> Fluid3DStepResult
{
    auto result = Fluid3DStepResult{};
    auto frame = gpu::Fluid3DFrame{};
    auto plan = gpu::Fluid3DPlan{};
    if (!gpu::makeFluid3DFrame(settings, input.delta, frame) || !gpu::makeFluid3DPlan(settings, plan) || (input.sprayCount && !input.sprays)) return result;
    for (const auto value : input.domainToEffect)
        if (!std::isfinite(value)) return result;
    result.valid = 1;
    const auto still = settings.still != 0;
    if (!still)
    {
        result.substeps = frame.substeps;
        work.discarded += frame.discardedDelta;
    }

    const auto domainToEffect = columnsOf(input.domainToEffect);
    auto recorder = Recorder{builder, settings};
    if (work.started != 0 && frame.substeps == 0)
    {
        if (input.sprayCount == 0 || work.sprayed == 0) return result;
        recorder.fields[static_cast<std::size_t>(Fluid3DField::Published)] =
            given(builder, input.fields[static_cast<std::size_t>(Fluid3DField::Published)], Module::Fluid3DSurfaceEvents, 0);
        recorder.spray(work, input, domainToEffect, 0);
        return result;
    }
    result.recorded = 1;
    const auto first = work.started == 0;
    work.started = 1;
    for (auto index = std::uint32_t{}; index < kLbFluid3DFields; ++index)
    {
        recorder.fields[index] = given(builder, input.fields[index], Module::Fluid3D, Write0);
        if (!first) continue;
        // A pooled grid holds what the last fluid left. Published has two vectors a cell.
        const auto cells = static_cast<std::uint32_t>(gpu::fluid3DCellCount(settings));
        clear(builder, recorder.fields[index], 16, index == static_cast<std::uint32_t>(Fluid3DField::Published) ? cells * 2 : cells);
    }
    recorder.nodes = given(builder, input.nodes, Module::Fluid3D, Nodes);
    const auto pushed = input.worldFields != kLbUnbound && input.worldFieldWords != 0;
    // ApplyForces and Fill have the words in their code, also when no Field is there: a word of the list then.
    recorder.world = pushed ? given(builder, input.worldFields, Module::Fluid3D, WorldFields) : zeros(builder, 4, Module::Fluid3D, WorldFields);

    const auto tabled = input.cells != kLbUnbound || input.cellsMade != 0;
    auto placed = gpu::Fluid3DConstants{};
    const auto volume = gpu::setFluid3DDomainToEffect(placed, domainToEffect);
    // delta 0: for the passes that move nothing.
    const auto constantsOf = [&](float delta)
    {
        auto constants = Fluid3DStepConstants{gpu::makeFluid3DConstants(settings, delta, work.time), tabled ? input.cellSlots : 0,
            tabled ? input.cellSize : 1.0f, volume ? settings.publishThreshold : std::numeric_limits<float>::max(),
            pushed ? input.worldFieldWords : 0};
        constants.fluid.domainToEffect = placed.domainToEffect;
        constants.fluid.effectToDomain = placed.effectToDomain;
        return append(builder.data, &constants, sizeof constants);
    };

    if (first)
    {
        if (settings.model == 2) recorder.pass({Fluid3DPass::InitializeWater, Fluid3DField::None, Fluid3DField::None, Fluid3DField::State}, constantsOf(0));
    }
    // The first list that has the words of the Fields: a fluid may start before its scope has any.
    const auto fills = settings.filledBy >= 0 && pushed && (still || work.filled == 0);
    if (fills)
    {
        recorder.pass({Fluid3DPass::Fill, Fluid3DField::None, Fluid3DField::None, Fluid3DField::State}, constantsOf(0));
        work.filled = 1;
    }
    if (first || fills) recorder.pass({Fluid3DPass::Output, Fluid3DField::Velocity, Fluid3DField::State, Fluid3DField::Published}, constantsOf(0));
    if (!still && frame.substeps != 0)
    {
        const auto start = static_cast<std::uint32_t>(builder.dispatches.size());
        auto constants = std::uint32_t{};
        for (auto substep = std::uint32_t{}; substep < frame.substeps; ++substep) // one after the other in the data: only the clock differs
        {
            const auto at = constantsOf(frame.stepDelta);
            if (substep == 0) constants = at;
            work.time += frame.stepDelta;
        }
        for (auto index = std::uint32_t{}; index < plan.count; ++index) recorder.pass(plan.passes[index], constants);
        if (frame.substeps > 1) builder.repeats.push_back({start, plan.count, frame.substeps, static_cast<std::uint32_t>(sizeof(Fluid3DStepConstants))});
    }
    recorder.spray(work, input, domainToEffect, static_cast<double>(frame.stepDelta) * frame.substeps);

    if (tabled || input.cpuGrid || input.gpuGrid)
    {
        const auto constants = constantsOf(0);
        if (tabled)
        {
            const auto cells = given(builder, input.cells, Module::Fluid3D, Cells);
            clear(builder, cells, 4, 4 + input.cellSlots * 5); // a head of four words, and five for each slot
            recorder.pass({Fluid3DPass::Output, Fluid3DField::Published}, constants, nullptr, cells);
            recorder.readBack(cells, input.cellsMade != 0 ? (4 + input.cellSlots * 5) * 4 : 0, input.cellsTag);
        }
        // The CPU's grid first: its copy is taken before the GPU's is written over it.
        if (input.cpuGrid)
        {
            const auto grid = gpu::kLbFluid3DFieldGrid(settings);
            recorder.pass(gpu::kLbFluid3DFieldGridDispatch, constants, grid.dims);
            recorder.readBack(recorder.field(Fluid3DField::Divergence), grid.dims[0] * grid.dims[1] * grid.dims[2] * 16, input.cpuGridTag);
        }
        if (input.gpuGrid)
            recorder.pass(gpu::kLbFluid3DFieldGridGpuDispatch, constants, gpu::kLbFluid3DFieldGrid(settings, gpu::kLbFluidFieldGpuLimit).dims);
    }
    if (input.volumeFields != kLbUnbound && input.volumeHeat != kLbUnbound)
    {
        const std::uint32_t size[4] = {settings.width, settings.height, settings.depth, 0};
        const auto velocity = given(builder, input.volumeFields, Module::Fluid3DVolumeTexture, 1), heat = given(builder, input.volumeHeat, Module::Fluid3DVolumeTexture, 2);
        builder.resources[velocity].kind = builder.resources[heat].kind = kLbTexture;
        const auto bound = bind(builder, {recorder.field(Fluid3DField::Published), velocity, heat});
        recorder.add(Module::Fluid3DVolumeTexture, 0, bound, append(builder.data, size, sizeof size), sizeof size, size[0], size[1], size[2]);
    }
    return result;
}

void addFluid3DStop(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input)
{
    if (work.sprayed != 0 && input.sprayCount != 0 && input.sprays)
    {
        auto recorder = Recorder{builder, settings};
        recorder.fields[static_cast<std::size_t>(Fluid3DField::Published)] =
            given(builder, input.fields[static_cast<std::size_t>(Fluid3DField::Published)], Module::Fluid3DSurfaceEvents, 0);
        recorder.spray(work, input, columnsOf(input.domainToEffect), 0);
    }
    work = {};
}

auto addFluid3DLight(Builder& builder, const gpu::Fluid3DLightPlan& plan, const Fluid3DLightTextures& textures) -> bool
{
    if (plan.cells[0] == 0 || plan.cells[1] == 0 || plan.cells[2] == 0 || (plan.embers != 0 && textures.embers == kLbUnbound)) return false;
    // Fluid3DLight.shader.json: Fields, Heat, Embers, Linear, EmbersOut, LightGrid; kernels Embers, Light. Fluid3DLightPoints has the same and
    // more constants, which lie behind the others in the plan.
    const auto module = plan.lights != 0 ? Module::Fluid3DLightPoints : Module::Fluid3DLight;
    const auto size = plan.lights != 0 ? sizeof plan.grid + sizeof plan.points : sizeof plan.grid;
    const auto texture = [&](std::uint32_t external, std::uint32_t slot)
    {
        if (external == kLbUnbound) return kLbUnbound;
        const auto index = given(builder, external, module, slot);
        builder.resources[index].kind = kLbTexture;
        return index;
    };
    const auto fields = texture(textures.fields, 0), heat = texture(textures.heat, 1), unread = texture(textures.unread, 2);
    const auto unwritten = texture(textures.unwritten, 4), grid = texture(textures.grid, 5);
    const auto constants = append(builder.data, plan.grid.data(), sizeof plan.grid);
    if (plan.lights != 0) append(builder.data, plan.points.data(), sizeof plan.points);
    const auto add = [&](std::uint32_t kernel, std::uint32_t bound)
    {
        addDispatch(builder, module, kernel, Stage::None, kernel, bound, constants, size, 1); // a step each: Light reads the embers
        for (auto axis = 0; axis < 3; ++axis) builder.dispatches.back().groups[axis] = (plan.cells[axis] + 3) / 4;
    };
    auto embers = unread;
    if (plan.embers != 0)
    {
        embers = texture(textures.embers, 4);
        add(0, bind(builder, {fields, heat, unread, kLbUnbound, embers, unwritten}));
    }
    add(1, bind(builder, {fields, heat, embers, kLbUnbound, unwritten, grid}));
    return true;
}

} // namespace liberafx::gpu_work
