// #579: which compute programs an effect needs (LbEffectPrograms.h). It follows the lists of LbGpuWork*.cpp; the engines' tests compare it
// with what they dispatched.
#include "liberafx/engine/Host/LbEffectPrograms.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

namespace liberafx::host
{
namespace effect_programs_detail
{
using gpu_work::Module;

constexpr auto bit(std::uint32_t kernel) noexcept -> std::uint32_t { return 1u << kernel; }

void addParameters(EffectPrograms& out, const draw::MaterialParameters& parameters)
{
    if (!parameters.empty()) out.add(Module::InstanceParameters, bit(parameters.world() ? 1 : 0));
}

// The steps of addMetaballs: balls have a ReduceBounds and a Splat, and shapes (#489) have others. An effect pays at its load for what it shows.
void addMetaballs(EffectPrograms& out, bool shapes)
{
    enum : std::uint32_t { Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat, March, FinalizeDraw, ReduceShapeBounds, SplatShapes };
    out.add(Module::Metaball, bit(Clear) | bit(FinalizeBounds) | bit(ClearGrid) | bit(March) | bit(FinalizeDraw) |
        (shapes ? bit(ReduceShapeBounds) | bit(SplatShapes) : bit(ReduceBounds) | bit(Splat)));
}

void addPointSet(EffectPrograms& out, const gpu_payload::PointSetPublish& set)
{
    out.add(set.topology == gpu_payload::kLbNoTopologyDraw ? Module::PointSetParticles : Module::PointSetTopology);
    out.add(Module::PointSetInstall);
}

void addTopology(EffectPrograms& out, const gpu_payload::TopologyDraw& draw, const EffectProgramOptions& options)
{
    using gpu_payload::TopologyRule;
    enum : std::uint32_t { Trail, Neighbors, Seed, Relax, Count, Build, Args }; // as GpuTopology.shader.json has them
    const auto rule = draw.rule;
    auto kernels = rule == TopologyRule::Trail ? bit(Trail) : 0u;
    if (rule == TopologyRule::Spatial || rule == TopologyRule::ShortestPath || rule == TopologyRule::Propagation) kernels |= bit(Neighbors);
    if (rule == TopologyRule::ShortestPath) kernels |= bit(Seed) | bit(Relax);
    if (rule == TopologyRule::Propagation) kernels |= bit(Relax);
    if (rule != TopologyRule::Custom) kernels |= bit(Count) | bit(Build);
    if (draw.joins()) // #524: these four come from the module for a Min Distance or a Join Group
    {
        out.add(Module::TopologyJoined, (kernels & bit(Neighbors) ? bit(0) : 0u) | (kernels & bit(Relax) ? bit(1) : 0u) | bit(2) | bit(3));
        kernels &= ~(bit(Neighbors) | bit(Relax) | bit(Count) | bit(Build));
    }
    if (draw.subdivisions <= 1) kernels |= bit(Args);
    out.add(Module::Topology, kernels);
    if (draw.custom) out.add(Module::TopologyCustom);
    if (draw.subdivisions > 1) out.add(Module::TopologyInterpolate);
    if (draw.renderGraph) out.add(Module::TopologyRender);
    if (!draw.publishOnly && draw.surface() && !(options.stripPixels && draw.proceduralMaterial)) out.add(Module::TopologySurface);
}

void addProgram(EffectPrograms& out, const gpu_payload::Program& program, bool fixedStep, const EffectProgramOptions& options)
{
    enum : std::uint32_t { Simulate, ClearEvents, PrepareSpawn };
    out.add(Module::Particles, bit(Simulate) | (program.eventSpawn ? bit(PrepareSpawn) : 0u));
    if (fixedStep) out.add(Module::ParticleBlend);
    if (!program.constraints.empty()) out.add(Module::Constraint);
    if (program.fieldSource) out.add(Module::FieldReduce);
    if (!program.particleFields.empty()) out.add(Module::FieldGather);
    for (const auto& set : program.pointSetPublishes)
    {
        addPointSet(out, set);
        if (set.events != 0) out.add(Module::Particles, bit(ClearEvents));
    }
    for (const auto& draw : program.topologyDraws) addTopology(out, draw, options);
    for (const auto& renderer : program.renderers)
    {
        out.add(Module::RenderGraph);
        if (renderer.sortMode != ParticleSortMode::None) out.add(Module::ParticleSort);
        addParameters(out, renderer.materialParameters);
        switch (renderer.kind)
        {
        case gpu_payload::RendererKind::Sprite: out.add(Module::SpriteInstances); out.add(Module::LiveInstances); break;
        case gpu_payload::RendererKind::Model: out.add(Module::ModelInstances); out.add(Module::LiveInstances); out.add(Module::MirroredModels); break;
        case gpu_payload::RendererKind::Metaball: addMetaballs(out, renderer.renderGraph.slots[4] > 0); break;
        case gpu_payload::RendererKind::Decal: break; // the engine reads its rows
        case gpu_payload::RendererKind::Light:
            if (renderer.light.type == draw::LightType::Fake) out.add(Module::FakeLightRows);
            break;
        }
    }
}

// A grid for Fluid Fields is asked for by the readers, which may be other effects.
void addFluids(EffectPrograms& out, const gpu_payload::ScopePayload& scope)
{
    for (const auto& fluid : scope.fluids2D)
    {
        auto plan = gpu::Fluid2DPlan{};
        if (!gpu::makeFluid2DPlan(fluid.settings, plan)) continue;
        const auto add = [&](gpu::Fluid2DPass pass) { out.add(Module::Fluid2D, bit(static_cast<std::uint32_t>(pass))); };
        for (auto index = std::uint32_t{}; index < plan.count; ++index) add(plan.passes[index].pass);
        if (fluid.settings.model == 1 || fluid.settings.model == 2) add(gpu::Fluid2DPass::InitializeWater);
        for (const auto pass : {gpu::Fluid2DPass::RenderDye, gpu::Fluid2DPass::RenderFields, gpu::Fluid2DPass::RenderColor}) add(pass);
        if (fluid.field.tags.empty()) continue;
        add(gpu::Fluid2DPass::FieldGrid);
        add(gpu::Fluid2DPass::FieldGridGpu);
    }
    for (const auto& fluid : scope.fluids3D)
    {
        auto plan = gpu::Fluid3DPlan{};
        if (!gpu::makeFluid3DPlan(fluid.settings, plan)) continue;
        const auto add = [&](gpu::Fluid3DPass pass) { out.add(Module::Fluid3D, bit(static_cast<std::uint32_t>(pass))); };
        for (auto index = std::uint32_t{}; index < plan.count; ++index) add(plan.passes[index].pass);
        add(gpu::Fluid3DPass::Output);
        if (fluid.settings.filledBy >= 0) add(gpu::Fluid3DPass::Fill);
        if (fluid.settings.model == 2) add(gpu::Fluid3DPass::InitializeWater);
        if (fluid.fieldSource) out.add(Module::Fluid3D, bit(10)); // Collect
        if (!fluid.field.tags.empty())
        {
            add(gpu::Fluid3DPass::FieldGrid);
            add(gpu::Fluid3DPass::FieldGridGpu);
        }
        out.add(Module::Fluid3DVolumeTexture);
        const auto light = bit(1) | (fluid.settings.model == 1 ? bit(0) : 0u); // Embers: a fire
        if (gpu::fluid3DLit(fluid.settings)) out.add(Module::Fluid3DLight, light);
        if (gpu::fluid3DWantsEffectLights(fluid.settings)) out.add(Module::Fluid3DLightPoints, light);
        for (const auto& spray : fluid.surfaceEvents)
        {
            out.add(Module::Fluid3DSurfaceEvents);
            addPointSet(out, spray.publish);
        }
    }
}

void addDraws(EffectPrograms& out, const draw::RenderDescription& description, const EffectProgramOptions& options)
{
    for (const auto& resource : description.procedural)
        if (resource.kind == draw::ProceduralKind::Texture) out.add(Module::Procedural);
    for (const auto& draw : description.draws)
    {
        if (options.cpuTopologies && draw.ribbon)
        {
            const auto& topology = draw.ribbon->topology;
            out.add(Module::Topology);
            if (ribbon_adapter::joinsPairs(topology.rule) && gpu::gpuTopologyJoins(topology.joinGroup, topology.minDistance)) out.add(Module::TopologyJoined);
        }
        const auto model = draw.kind == draw::Kind::Model;
        if (!options.cpuDraws || (draw.kind != draw::Kind::Sprite && !model) || (model && draw.proceduralModel) || !draw.gpuRenderGraph ||
            !draw.gpuRenderGraph->program)
            continue;
        out.add(Module::RenderGraph);
        // A graph without a Position output draws alone.
        if (options.batches && !model && draw.gpuRenderGraph->program->slots[0] >= 0) out.add(Module::RenderGraphBatch);
        out.add(model ? Module::ModelInstances : Module::SpriteInstances);
        if (model) out.add(Module::MirroredModels, bit(1)); // Split
        if (draw.sortMode != ParticleSortMode::None) out.add(Module::ParticleSort);
        addParameters(out, draw.materialParameters);
        out.add(Module::Reach, bit(0) | (draw.materialParameters.port(draw::kLbWorldOffsetChannel) >= 0 ? bit(1) : 0u));
    }
}
} // namespace effect_programs_detail

auto effectPrograms(const EffectPlan& plan, const EffectProgramOptions& options) -> EffectPrograms
{
    auto out = EffectPrograms{};
    for (auto scope = std::size_t{}; scope < plan.scopes(); ++scope)
    {
        auto render = std::shared_ptr<const draw::RenderDescription>{};
        if (plan.render(scope, options.featureLevel, render, nullptr, false) == Result::Ok) effect_programs_detail::addDraws(out, *render, options);
        auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{};
        if (plan.gpu(scope, options.featureLevel, gpu) != Result::Ok) continue;
        for (const auto& program : gpu->programs) effect_programs_detail::addProgram(out, program, plan.package().fixedStepRate != 0, options);
        effect_programs_detail::addFluids(out, *gpu);
    }
    return out;
}

auto unpreparedText(const EffectPlan& plan, std::uint32_t featureLevel, std::string_view asset, std::string_view call) -> std::string
{
    auto shows = false;
    for (auto scope = std::size_t{}; !shows && scope < plan.scopes(); ++scope)
    {
        auto render = std::shared_ptr<const draw::RenderDescription>{};
        auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{};
        shows = (plan.render(scope, featureLevel, render, nullptr, false) == Result::Ok && !(render->draws.empty() && render->procedural.empty())) ||
            (plan.gpu(scope, featureLevel, gpu) == Result::Ok && !(gpu->programs.empty() && gpu->fluids2D.empty() && gpu->fluids3D.empty()));
    }
    if (!shows) return {};
    return std::string{asset} + " plays, but its shaders were not prepared. On a PC that has not shown it before, the game can stand still "
        "for seconds while the graphics driver compiles them. Call " + std::string{call} + " in a loading screen or at the start of the game. "
        "(Development builds say this once for each effect asset.)";
}
} // namespace liberafx::host
