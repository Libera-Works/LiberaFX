// #304: the compute programs of one package (PackageGpuRenderer::Impl::createPrograms) and making them ahead of the first
// play (PackageGpuRenderer::prewarmPrograms). The programs themselves are shared by every player (sharedCompute).
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotProjectShader.h"
#include "LiberaFxGodotShaderCache.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <algorithm>

namespace liberafx::godot_adapter {

auto PackageGpuRenderer::Impl::createPrograms(bool fixedStep, String& error) -> Result
{
    const auto program = [&](const char* source, const char* name, RID& shader, RID& pipeline) {
        return sharedCompute(*device, source, name, shader, pipeline, error);
    };
    const auto any = [&](const auto& uses) {
        return std::any_of(emitters.begin(), emitters.end(), uses) ||
            std::any_of(templates.begin(), templates.end(), [&](const auto& definition) {
                return std::any_of(definition.emitters.begin(), definition.emitters.end(), uses);
            });
    };
    // The simulation; PrepareSpawn only when a system spawns per GPU event (#212).
    const auto stepKernels = any([](const EmitterConfig& config) { return config.eventSpawnPerEvent != 0; }) ? 0b101u : 0b001u;
    // #326: one interpreter for all effects. When the project's does not compile, only the effects that need it stop.
    auto own = project_shader::current();
    const auto ownKernel = GpuWorkKernel{"LiberaFX gpu-particle Simulate with the project's operators", own ? own->simulate.c_str() : nullptr};
    if (own && stepPrograms.create(*device, gpu_work::Module::Particles, error, stepKernels, &ownKernel) != Result::Ok)
    {
        error = project_shader::failed(*own, error);
        if (any([](const EmitterConfig& config) {
                return std::any_of(config.kernels.begin(), config.kernels.end(), [](const Kernel& kernel) {
                    return gpu_payload::usesProjectOperators(kernel.packet.ptr(), static_cast<std::size_t>(kernel.packet.size()));
                });
            }))
            return Result::NotReady;
        error = String();
        own.reset();
    }
    if ((!own && stepPrograms.create(*device, gpu_work::Module::Particles, error, stepKernels) != Result::Ok) ||
        !program(kLbPublishSource, "LiberaFX GPU particle presentation", publishShader, publishPipeline) ||
        graphPrograms.create(*device, gpu_work::Module::RenderGraph, error) != Result::Ok ||
        modelPrograms.create(*device, gpu_work::Module::ModelInstances, error) != Result::Ok ||
        // GPU sprites (sprite-materials.md): quad instances, and their channels' copy into a texture.
        spritePrograms.create(*device, gpu_work::Module::SpriteInstances, error) != Result::Ok ||
        !program(kLbSpriteChannelsSource, "LiberaFX GPU sprite channel shader", channelShader, channelPipeline))
        return Result::NotReady;
    // The rest only when a system of the package, or of one of its templates, uses them.
    auto result = Result::Ok;
    if (any([](const EmitterConfig& config) { return !config.topologyDraws.empty(); }))
        result = topologyPipelines.create(*device, any([](const EmitterConfig& config) {
            return std::any_of(config.topologyDraws.begin(), config.topologyDraws.end(), [](const GpuTopologyDraw& draw) { return draw.settings->joins(); });
        }), error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return config.metaball; }))
        result = metaballPipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.simulated().constraints.empty(); }))
        result = constraintPrograms.create(*device, gpu_work::Module::Constraint, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return config.sortMode != 0; })) // #168
        result = sortPrograms.create(*device, gpu_work::Module::ParticleSort, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.withoutNode() && !config.metaball; })) // #295
        result = livePrograms.create(*device, gpu_work::Module::LiveInstances, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.materialParameters.empty(); })) // #300
        result = gpu_detail::prepareParameterPrograms(*device,
            any([](const EmitterConfig& config) { return config.materialParameters.world(); }), error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return config.simulated().fieldSource.has_value(); }))
        result = fieldPrograms[0].create(*device, gpu_work::Module::FieldReduce, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.simulated().particleFields.empty(); }))
        result = fieldPrograms[1].create(*device, gpu_work::Module::FieldGather, error);
    if (result == Result::Ok) result = preparePointSetPipelines(*device, pointSetPipelines, emitters, templates, error);
    if (result == Result::Ok && volumes && volumes->fillsPointSets() && !pointSetPipelines.ready()) // #399
        result = pointSetPipelines.create(*device, error);
    if (result == Result::Ok && fixedStep) result = blendPrograms.create(*device, gpu_work::Module::ParticleBlend, error); // #250
    return result;
}

void PackageGpuRenderer::prewarmPrograms(const host::EffectPlan& plan, const Textures& textureBindings)
{
    const auto& package = plan.package();
    auto* server = RenderingServer::get_singleton();
    if (!Thread::is_main_thread() || !server || !server->get_rendering_device()) return;
    auto impl = std::make_shared<Impl>();
    auto error = String{};
    const auto level = featureLevel(package); // #391
    for (auto scope = std::size_t{}; scope < plan.scopes(); ++scope)
    {
        auto config = GpuScopeConfig{};
        // A scope that cannot be read (an unbound texture, say) is left to play, which reports it.
        if (readGpuScope(plan, scope, level, textureBindings, config, error) != Result::Ok || config.emitters.empty()) continue;
        auto definition = EmitterTemplate{};
        definition.emitters = std::move(config.emitters);
        impl->templates.push_back(std::move(definition));
    }
    if (impl->templates.empty()) return;
    const auto result = impl->runOnRenderThread([&]() -> Result {
        impl->device = server->get_rendering_device();
        return impl->device ? impl->createPrograms(package.fixedStepRate != 0, error) : Result::NotReady;
    }, error);
    if (result != Result::Ok) UtilityFunctions::push_warning("Libera FX prewarm: ", error);
}

} // namespace liberafx::godot_adapter
