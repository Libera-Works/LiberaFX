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
    // #326: one interpreter for all effects. When the project's does not compile, only the effects that need it stop.
    auto own = project_shader::current();
    if (own && !program(own->simulate.c_str(), "LiberaFX LGPK v1 with the project's operators", shader, pipeline))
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
    if ((!own && !program(kLbComputeSource, "LiberaFX LGPK v1", shader, pipeline)) ||
        !program(kLbPublishSource, "LiberaFX GPU particle presentation", publishShader, publishPipeline) ||
        !program(kLbRenderGraphSource, "LiberaFX GPU Render Graph", renderShader, renderPipeline) ||
        !program(kLbModelInstancesSource, "LiberaFX GPU model instances", modelShader, modelPipeline) ||
        // GPU sprites (sprite-materials.md): quad instances, and their channels' copy into a texture.
        !program(kLbSpriteInstancesSource, "LiberaFX GPU sprite instance shader", spriteShader, spritePipeline) ||
        !program(kLbSpriteChannelsSource, "LiberaFX GPU sprite channel shader", channelShader, channelPipeline))
        return Result::NotReady;
    // The rest only when a system of the package, or of one of its templates, uses them.
    auto result = Result::Ok;
    if (any([](const EmitterConfig& config) { return !config.topologyDraws.empty(); }))
        result = topologyPipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return config.metaball; }))
        result = metaballPipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.constraints.empty(); }))
        result = constraintPipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return config.sortMode != 0; })) // #168
        result = sortPipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.decal && !config.metaball; })) // #295
        result = livePipelines.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.materialParameters.empty(); })) // #300
        result = gpu_detail::prepareParameterPrograms(*device,
            any([](const EmitterConfig& config) { return config.materialParameters.world(); }), error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.fieldSource.tags.empty(); }))
        result = fieldReducePipeline.create(*device, error);
    if (result == Result::Ok && any([](const EmitterConfig& config) { return !config.particleFields.empty(); }))
        result = fieldGatherPipeline.create(*device, error);
    if (result == Result::Ok) result = preparePointSetPipelines(*device, pointSetPipelines, emitters, templates, error);
    if (result == Result::Ok && volumes && volumes->fillsPointSets() && !pointSetPipelines.ready()) // #399
        result = pointSetPipelines.create(*device, error);
    if (result == Result::Ok) result = prepareEventSpawnPipeline(*device, eventSpawnPipeline, emitters, templates, error); // #212
    if (result == Result::Ok && fixedStep) result = blendPipeline.create(*device, error); // #250
    return result;
}

void PackageGpuRenderer::prewarmPrograms(const SpawnablePackage& package, const Textures& textureBindings)
{
    auto* server = RenderingServer::get_singleton();
    if (!Thread::is_main_thread() || !server || !server->get_rendering_device()) return;
    auto impl = std::make_shared<Impl>();
    auto error = String{};
    const auto level = featureLevel(package); // #391
    const auto read = [&](const auto& scope, const auto& containers, const auto& programs) {
        auto config = GpuScopeConfig{};
        // A scope that cannot be read (an unbound texture, say) is left to play, which reports it.
        if (readGpuScope(containers, programs, scope, level, textureBindings, config, error) != Result::Ok || config.emitters.empty()) return;
        auto definition = EmitterTemplate{};
        definition.emitters = std::move(config.emitters);
        impl->templates.push_back(std::move(definition));
    };
    read(package.rootRenderConfiguration, package.rootGpuContainersJson, package.rootGpuProgramsJson);
    for (const auto& entry : package.templates) read(entry.renderConfiguration, entry.gpuContainersJson, entry.gpuProgramsJson);
    if (impl->templates.empty()) return;
    const auto result = impl->runOnRenderThread([&]() -> Result {
        impl->device = server->get_rendering_device();
        return impl->device ? impl->createPrograms(package.fixedStepRate != 0, error) : Result::NotReady;
    }, error);
    if (result != Result::Ok) UtilityFunctions::push_warning("Libera FX prewarm: ", error);
}

} // namespace liberafx::godot_adapter
