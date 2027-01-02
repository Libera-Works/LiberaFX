// #304: the compute programs of one package (PackageGpuRenderer::Impl::createPrograms) and making them ahead of the first
// play (PackageGpuRenderer::prewarmPrograms). The programs themselves are shared by every player (sharedCompute).
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotProjectShader.h"
#include "LiberaFxGodotShaderCache.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <algorithm>

namespace liberafx::godot_adapter {

auto PackageGpuRenderer::Impl::createPrograms(const host::EffectPrograms& uses, String& error) -> Result
{
    using gpu_work::Module;
    const auto program = [&](const char* source, const char* name, RID& shader, RID& pipeline) {
        return sharedCompute(*device, source, name, shader, pipeline, error);
    };
    // The simulation; PrepareSpawn only when a system spawns per GPU event (#212). ClearEvents never: Godot clears a buffer itself.
    const auto stepKernels = uses.of(Module::Particles) & 0b101u;
    // #326: one interpreter for all effects. When the project's does not compile, only the effects that need it stop.
    auto own = project_shader::current();
    const auto ownKernel = GpuWorkKernel{"LiberaFX gpu-particle Simulate with the project's operators", own ? own->simulate.c_str() : nullptr};
    if (own && stepPrograms.create(*device, Module::Particles, error, stepKernels, &ownKernel) != Result::Ok)
    {
        error = project_shader::failed(*own, error);
        const auto needsOwn = [](const EmitterConfig& config) {
            return std::any_of(config.kernels.begin(), config.kernels.end(), [](const Kernel& kernel) {
                return gpu_payload::usesProjectOperators(kernel.packet.ptr(), static_cast<std::size_t>(kernel.packet.size()));
            });
        };
        if (std::any_of(emitters.begin(), emitters.end(), needsOwn) || std::any_of(templates.begin(), templates.end(), [&](const auto& definition) {
                return std::any_of(definition.emitters.begin(), definition.emitters.end(), needsOwn); }))
            return Result::NotReady;
        error = String();
        own.reset();
    }
    if ((!own && stepPrograms.create(*device, Module::Particles, error, stepKernels) != Result::Ok) ||
        !program(kLbPublishSource, "LiberaFX GPU particle presentation", publishShader, publishPipeline))
        return Result::NotReady;
    // The rest only when a system of the package, or of one of its templates, uses them.
    auto result = Result::Ok;
    const auto make = [&](GpuWorkPrograms& programs, Module module) {
        if (result == Result::Ok && uses.has(module)) result = programs.create(*device, module, error);
    };
    make(graphPrograms, Module::RenderGraph);
    make(modelPrograms, Module::ModelInstances);
    make(mirrorPrograms, Module::MirroredModels); // #631
    make(spritePrograms, Module::SpriteInstances); // quad instances, and their channels' copy into a texture (sprite-materials.md)
    if (result == Result::Ok && uses.has(Module::SpriteInstances) &&
        !program(kLbSpriteChannelsSource, "LiberaFX GPU sprite channel shader", channelShader, channelPipeline))
        result = Result::NotReady;
    if (result == Result::Ok && uses.has(Module::Topology)) result = topologyPipelines.create(*device, uses.has(Module::TopologyJoined), error);
    if (result == Result::Ok && uses.has(Module::Metaball)) result = metaballPipelines.create(*device, uses.of(Module::Metaball), error);
    make(constraintPrograms, Module::Constraint);
    make(sortPrograms, Module::ParticleSort); // #168
    make(livePrograms, Module::LiveInstances); // #295
    if (result == Result::Ok && uses.has(Module::InstanceParameters)) // #300
        result = gpu_detail::prepareParameterPrograms(*device, (uses.of(Module::InstanceParameters) & 2u) != 0, error);
    make(fieldPrograms[0], Module::FieldReduce);
    make(fieldPrograms[1], Module::FieldGather);
    if (result == Result::Ok && uses.has(Module::PointSetInstall) && !pointSetPipelines.ready()) result = pointSetPipelines.create(*device, error);
    make(blendPrograms, Module::ParticleBlend); // #250
    return result;
}

void PackageGpuRenderer::prewarmPrograms(const host::EffectPlan& plan, bool batchDraws)
{
    auto* server = RenderingServer::get_singleton();
    if (!Thread::is_main_thread() || !server || !server->get_rendering_device()) return;
    project_shader::current(); // #326: the project's operators are known before a package names them
    const auto uses = host::effectPrograms(plan, {featureLevel(plan.package()), gpu_detail::cpuSpritesOnGpu(), batchDraws});
    if (std::all_of(uses.kernels.begin(), uses.kernels.end(), [](auto kernels) { return kernels == 0; })) return;
    auto impl = std::make_shared<Impl>();
    auto error = String{};
    const auto result = impl->runOnRenderThread([&]() -> Result {
        impl->device = server->get_rendering_device();
        if (!impl->device) return Result::NotReady;
        // sharedCompute keeps the programs. A fluid makes all of its module when it starts.
        for (auto index = std::uint32_t{}; index < uses.kernels.size(); ++index)
        {
            const auto module = static_cast<gpu_work::Module>(index);
            if (!uses.has(module) || module == gpu_work::Module::Particles) continue;
            const auto kernels = module >= gpu_work::Module::Fluid3D ? host::kLbEveryKernel : uses.of(module);
            if (const auto made = GpuWorkPrograms{}.create(*impl->device, module, error, kernels); made != Result::Ok) return made;
        }
        if (uses.has(gpu_work::Module::Particles))
            if (const auto made = impl->createPrograms(uses, error); made != Result::Ok) return made;
        return gpu_detail::prepareCpuDrawPrograms(*impl->device, uses, error);
    }, error);
    if (result != Result::Ok) UtilityFunctions::push_warning("Libera FX prewarm: ", error);
}

} // namespace liberafx::godot_adapter
