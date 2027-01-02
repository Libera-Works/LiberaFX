// The work of a Fluid 2D as a list (docs/design/fluid-lists.md, #574; Fluid2D.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"

#include <cmath>

namespace liberafx::gpu_work {
namespace gpu_work_fluid2d_detail {
using namespace gpu_work_detail;
using gpu::Fluid2DField;
using gpu::Fluid2DPass;

// Fluid2D.shader.json: resources and constants in its order. Its kernels have the order of Fluid2DPass.
struct Fluid2DSlot { enum : std::uint32_t { Read0, Read1, Write0, Write1, Output, WorldFields, SourceMapSampler, SourceMap }; }; // its own scope: Unreal builds the file of the 3D with this one
static_assert(static_cast<std::uint32_t>(Fluid2DPass::RenderColor) == 12 && static_cast<std::uint32_t>(Fluid2DPass::SharpenWater) == 18);

// One fluid's part of a list.
struct Recorder2D final
{
    Builder& builder;
    const gpu::Fluid2DSettings& settings;
    std::uint32_t fields[kLbFluid2DFields]{}, dye = kLbUnbound, raw = kLbUnbound, color = kLbUnbound, world = kLbUnbound, sourceMap = kLbUnbound;

    auto field(Fluid2DField value) const noexcept -> std::uint32_t { return value == Fluid2DField::None ? kLbUnbound : fields[static_cast<std::size_t>(value)]; }

    auto outputOf(Fluid2DPass pass) const noexcept -> std::uint32_t
    {
        return pass == Fluid2DPass::RenderDye ? dye : pass == Fluid2DPass::RenderFields ? raw : pass == Fluid2DPass::RenderColor ? color : kLbUnbound;
    }

    // Each pass reads what the one before wrote, so each has a step of its own.
    void pass(const gpu::Fluid2DDispatch& dispatch, std::uint32_t constants, std::uint32_t width, std::uint32_t height)
    {
        const auto bound = bind(builder, {field(dispatch.read0), field(dispatch.read1), field(dispatch.write0), field(dispatch.write1),
            outputOf(dispatch.pass), world, kLbUnbound, dispatch.pass == Fluid2DPass::FlowMap ? sourceMap : kLbUnbound});
        const auto step = static_cast<std::uint32_t>(builder.dispatches.size());
        addDispatch(builder, Module::Fluid2D, static_cast<std::uint32_t>(dispatch.pass), Stage::None, step, bound, constants, sizeof(gpu::Fluid2DUniforms),
            (width + 7) / 8);
        builder.dispatches.back().groups[1] = (height + 7) / 8;
    }
    void pass(const gpu::Fluid2DDispatch& dispatch, std::uint32_t constants) { pass(dispatch, constants, settings.width, settings.height); }

    auto texture(std::uint32_t external, std::uint32_t slot) -> std::uint32_t
    {
        const auto index = given(builder, external, Module::Fluid2D, slot);
        builder.resources[index].kind = kLbTexture;
        return index;
    }
};

} // namespace gpu_work_fluid2d_detail

using namespace gpu_work_fluid2d_detail;

auto fluid2DNeedsStep(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, std::uint32_t readers, bool lost) noexcept -> bool
{
    gpu::updateFluidServed(readers, lost, work.served);
    gpu::updateFluidServed(readers, lost, work.partly);
    return !gpu::fluid2DStandsStill(settings, readers, work.served);
}

auto fluid2DWaitsForMap(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, std::uint32_t readers, bool whole) noexcept -> bool
{
    if (settings.model != 4) return false;
    if (whole)
    {
        work.waited = 0;
        return false;
    }
    if (work.waited < kLbFlowMapPatience)
    {
        ++work.waited;
        return true;
    }
    return (readers & ~(work.served | work.partly)) == 0;
}

auto addFluid2DStep(Builder& builder, Fluid2DWork& work, const gpu::Fluid2DSettings& settings, const Fluid2DStep& input) -> Fluid2DStepResult
{
    auto result = Fluid2DStepResult{};
    auto frame = gpu::Fluid2DFrame{};
    auto plan = gpu::Fluid2DPlan{};
    if (!gpu::makeFluid2DFrame(settings, input.delta, frame) || !gpu::makeFluid2DPlan(settings, plan)) return result;
    if (settings.model == 4 && input.sourceMap == kLbUnbound) return result;
    double domainToEffect[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
        {
            const auto value = input.domainToEffect[row * 4 + column];
            if (!std::isfinite(value)) return result;
            domainToEffect[column * 4 + row] = value;
        }
    result.valid = 1;
    result.substeps = frame.substeps;
    work.discarded += frame.discardedDelta;
    if (work.started != 0 && frame.substeps == 0) return result;
    result.recorded = 1;
    const auto first = work.started == 0;
    work.started = 1;

    auto recorder = Recorder2D{builder, settings};
    for (auto index = std::uint32_t{}; index < kLbFluid2DFields; ++index)
    {
        recorder.fields[index] = given(builder, input.fields[index], Module::Fluid2D, Fluid2DSlot::Write0);
        if (first) clear(builder, recorder.fields[index], 16, settings.width * settings.height); // a pooled grid holds what the last fluid left
    }
    recorder.dye = recorder.texture(input.dye, Fluid2DSlot::Output);
    recorder.raw = recorder.texture(input.raw, Fluid2DSlot::Output);
    recorder.color = recorder.texture(input.color, Fluid2DSlot::Output);
    if (settings.model == 4) recorder.sourceMap = recorder.texture(input.sourceMap, Fluid2DSlot::SourceMap);
    const auto pushed = input.worldFields != kLbUnbound && input.worldFieldWords != 0;
    // ApplyForces has the words in its code, also when nothing pushes: a word of the list then.
    recorder.world = pushed ? given(builder, input.worldFields, Module::Fluid2D, Fluid2DSlot::WorldFields) : zeros(builder, 4, Module::Fluid2D, Fluid2DSlot::WorldFields);

    // delta 0: for the passes that move nothing.
    const auto constantsOf = [&](float delta)
    {
        auto constants = gpu::makeFluid2DUniforms(settings, delta, work.time);
        gpu::setFluid2DDomainToEffect(constants, domainToEffect); // a matrix without a volume: no Field pushes it
        constants.worldFieldWordCount = pushed ? input.worldFieldWords : 0;
        if (settings.model == 4 && input.sourceMapFromBottom) constants.reaction[0] = 1;
        return append(builder.data, &constants, sizeof constants);
    };

    if (first)
    {
        // The textures too: a pooled one shows the last fluid. Fields of zeros give empty textures.
        const auto constants = constantsOf(0);
        if (settings.model == 1 || settings.model == 2)
            recorder.pass({Fluid2DPass::InitializeWater, Fluid2DField::None, Fluid2DField::None, Fluid2DField::Dye}, constants);
        recorder.pass({Fluid2DPass::RenderDye, Fluid2DField::Dye}, constants);
        recorder.pass({Fluid2DPass::RenderFields, Fluid2DField::Velocity, Fluid2DField::Dye}, constants);
        recorder.pass({Fluid2DPass::RenderColor, Fluid2DField::Dye}, constants);
    }
    if (frame.substeps != 0)
    {
        const auto start = static_cast<std::uint32_t>(builder.dispatches.size());
        auto constants = std::uint32_t{};
        for (auto substep = std::uint32_t{}; substep < frame.substeps; ++substep) // one after the other in the data: only the clock differs
        {
            result.constants = constantsOf(frame.stepDelta);
            if (substep == 0) constants = result.constants;
            work.time += frame.stepDelta;
        }
        for (auto index = std::uint32_t{}; index < plan.count; ++index) recorder.pass(plan.passes[index], constants);
        if (frame.substeps > 1) builder.repeats.push_back({start, plan.count, frame.substeps, static_cast<std::uint32_t>(sizeof(gpu::Fluid2DUniforms))});
    }
    if (input.cpuGrid || input.gpuGrid)
    {
        const auto constants = constantsOf(0);
        const auto serve = [&](std::uint32_t reader)
        {
            if (frame.substeps == 0) return;
            (input.sourceMapWhole != 0 ? work.served : work.partly) |= reader;
        };
        // The CPU's grid first: its copy is taken before the GPU's is written over it.
        if (input.cpuGrid)
        {
            const auto grid = gpu::kLbFluid2DFieldGrid(settings);
            recorder.pass(gpu::kLbFluid2DFieldGridDispatch, constants, grid.dims[0], grid.dims[1]);
            builder.readbacks.push_back({static_cast<std::uint32_t>(builder.dispatches.size()), recorder.field(Fluid2DField::Divergence),
                grid.dims[0] * grid.dims[1] * 16, input.cpuGridTag});
            serve(gpu::kLbFluidReadByCpu);
        }
        if (input.gpuGrid)
        {
            const auto grid = gpu::kLbFluid2DFieldGrid(settings, gpu::kLbFluidFieldGpuLimit);
            recorder.pass(gpu::kLbFluid2DFieldGridGpuDispatch, constants, grid.dims[0], grid.dims[1]);
            serve(gpu::kLbFluidReadByGpu);
        }
    }
    return result;
}

} // namespace liberafx::gpu_work
