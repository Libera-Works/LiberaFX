// PackageGpuRenderer::create: builds the GPU renderer (programs, emitters, resources) from a package.
#include "liberafx/host/LbFrameInputs.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuSpatial.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/LbWorldFieldPack.h"
#include "LiberaFxGodotCameraProjection.h"
#include <array>

namespace liberafx::godot_adapter {

auto PackageGpuRenderer::create(const SpawnablePackage& package, const Textures& textureBindings,
    std::unique_ptr<PackageGpuRenderer>& out, godot::String& error, const ModelResolver& resolveModel,
    const SpriteMaterialResolver& resolveSpriteMaterial) -> Result
{
    // Each GPU Model Renderer's model, with its material overrides, from the player's bindings.
    const auto resolveModels = [&](std::vector<EmitterConfig>& configs) -> Result
    {
        for (auto& config : configs)
        {
            // #181: each GPU Ribbon Renderer's Material pin (none, procedural or a bound Engine Material).
            for (auto& topology : config.topologyDraws)
            {
                if (topology.materialSource.material == "builtin:default-ribbon") continue;
                const auto read = resolveSpriteMaterial ? resolveSpriteMaterial(topology.materialSource, topology.materialChoice)
                    : sprites::readMaterial(topology.materialSource, {}, {}, topology.materialChoice);
                if (read != Result::Ok)
                    return fail(error, "The GPU ribbon renderer's material or its textures are unbound", read);
            }
            if (config.decal)
            {
                // #175 a decal: one white texel (the whole box in the colour, #282), or the textures of a bound Engine Material (BaseMaterial3D).
                if (config.spriteSource.material == "builtin:default-decal")
                {
                    config.spriteMaterial = sprites::MaterialChoice{};
                    continue;
                }
                const auto read = resolveSpriteMaterial ? resolveSpriteMaterial(config.spriteSource, config.spriteMaterial)
                    : sprites::readMaterial(config.spriteSource, {}, {}, config.spriteMaterial);
                if (read != Result::Ok)
                    return fail(error, "The GPU decal renderer's material is unbound", read);
                continue;
            }
            if (config.metaball)
            {
                // A metaball surface: the built-in default (lit vertex colour), a Procedural Material, or an
                // Engine Material, which the Godot GPU surface cannot run (it draws the default; see attachEmitter).
                if (config.spriteSource.material == "builtin:default-metaball")
                {
                    config.spriteMaterial = sprites::MaterialChoice{};
                    continue;
                }
                const auto read = resolveSpriteMaterial ? resolveSpriteMaterial(config.spriteSource, config.spriteMaterial)
                    : sprites::readMaterial(config.spriteSource, {}, {}, config.spriteMaterial);
                if (read != Result::Ok)
                    return fail(error, "The GPU metaball renderer's material or its textures are unbound", read);
                if (config.spriteMaterial.kind == sprites::MaterialKind::Procedural &&
                    config.spriteMaterial.procedural != config.proceduralMaterial)
                    return fail(error, "The GPU metaball renderer's procedural material disagrees with its binding");
                continue;
            }
            if (!config.model)
            {
                // The sprite's material (sprite-materials.md): built-in, procedural or a bound Engine Material.
                const auto read = resolveSpriteMaterial ? resolveSpriteMaterial(config.spriteSource, config.spriteMaterial)
                    : sprites::readMaterial(config.spriteSource, {}, {}, config.spriteMaterial);
                if (read != Result::Ok)
                    return fail(error, "The GPU sprite renderer's material or its textures are unbound", read);
                if (config.spriteMaterial.kind == sprites::MaterialKind::Procedural &&
                    config.spriteMaterial.procedural != config.proceduralMaterial)
                    return fail(error, "The GPU sprite renderer's procedural material disagrees with its binding");
                continue;
            }
            // #181: a Procedural Model's mesh exists once its scope does (bindProceduralMaterials).
            if (!config.proceduralModel.empty()) continue;
            if (!resolveModel || resolveModel(config.modelSource, config.modelMesh, config.modelInputs) != Result::Ok || config.modelMesh.is_null())
                return fail(error, "The GPU model renderer's model or materials are unbound", Result::InvalidArgument);
        }
        return Result::Ok;
    };
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || out) {
        return fail(error, "GPU playback must be created on Godot's main thread with an empty result",
            Result::Busy);
    }
    auto impl = std::make_shared<Impl>();
    auto root = GpuScopeConfig{};
    auto result = readGpuScope(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration,
        textureBindings, root, error);
    auto& rootFluids = root.fluids;
    auto& rootVolumes = root.volumes;
    auto& rootEmitters = root.emitters;
    impl->drawBindings = std::move(root.drawBindings);
    if (result == Result::Ok) result = resolveModels(rootEmitters);
    if (result != Result::Ok) {
        return result;
    }
    for (auto& config : rootEmitters)
    {
        config.renderBlend = package.fixedStepRate != 0; // #250
        impl->emitters.push_back(impl->makeEmitter(std::move(config)));
    }
    if (package.autoDestroyWhenIdle && !package.dynamicEmissionKeepAlive &&
        (!impl->emitters.empty() || !rootFluids.empty() || !rootVolumes.empty())) {
        return fail(error, "Root GPU playback requires package AutoDestroyWhenIdle to be disabled",
            Result::UnsupportedBinary);
    }
    for (const auto& entry : package.templates) {
        auto definition = EmitterTemplate{};
        definition.containerId = entry.containerId;
        auto scope = GpuScopeConfig{};
        result = readGpuScope(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, textureBindings, scope, error);
        definition.emitters = std::move(scope.emitters);
        definition.fluids = std::move(scope.fluids);
        definition.volumes = std::move(scope.volumes);
        definition.drawBindings = std::move(scope.drawBindings);
        definition.parentScopes = std::move(scope.parentScopes);
        if (result == Result::Ok) result = resolveModels(definition.emitters);
        if (result != Result::Ok) {
            return result;
        }
        for (auto& config : definition.emitters) config.renderBlend = package.fixedStepRate != 0; // #250
        if (!definition.emitters.empty() || !definition.fluids.empty() || !definition.volumes.empty()) {
            impl->templates.push_back(std::move(definition));
        }
    }
    auto fluidTemplates = std::vector<Fluid2DTemplate>{};
    for (const auto& definition : impl->templates) {
        if (!definition.fluids.empty()) {
            fluidTemplates.push_back({definition.containerId, definition.fluids});
        }
    }
    if (!rootFluids.empty() || !fluidTemplates.empty()) {
        result = PackageFluid2DRenderer::create(std::move(rootFluids), std::move(fluidTemplates),
            impl->fluids, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    auto volumeTemplates = std::vector<Fluid3DTemplate>{};
    for (const auto& definition : impl->templates)
        if (!definition.volumes.empty()) volumeTemplates.push_back({definition.containerId, definition.volumes});
    if (!rootVolumes.empty() || !volumeTemplates.empty())
    {
        result = PackageFluid3DRenderer::create(std::move(rootVolumes), std::move(volumeTemplates), impl->volumes, error);
        if (result != Result::Ok) return result;
    }
    if (impl->emitters.empty() && impl->templates.empty() && !impl->fluids && !impl->volumes) {
        return Result::Ok;
    }

    auto* server = godot::RenderingServer::get_singleton();
    const auto hasParticles = !impl->emitters.empty() ||
        std::any_of(impl->templates.begin(), impl->templates.end(),
            [](const auto& definition) { return !definition.emitters.empty(); });
    for (auto& emitter : impl->emitters)
    {
        result = resolveGeneratedEmitterTextures(emitter, impl->fluids.get(), impl->volumes.get(), error);
        if (result != Result::Ok) return result;
    }
    if (hasParticles) {
        result = impl->runOnRenderThread([&]() -> Result {
            impl->device = server ? server->get_rendering_device() : nullptr;
            if (!impl->device) {
                return fail(error, "Godot GPU particles require the global RenderingDevice; "
                    "Compatibility and headless/null devices are not supported", Result::NotReady);
            }
            auto sampler = Ref<RDSamplerState>{};
            sampler.instantiate(); sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            impl->fieldSampler = impl->device->sampler_create(sampler);
            auto format = Ref<RDTextureFormat>{}; format.instantiate();
            format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
            format->set_width(1); format->set_height(1); format->set_depth(1); format->set_array_layers(1);
            format->set_mipmaps(1); format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
            format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
            auto view = Ref<RDTextureView>{}; view.instantiate();
            auto blank = PackedByteArray{}; blank.resize(16); blank.fill(0);
            auto images = TypedArray<PackedByteArray>{}; images.append(blank);
            impl->emptyField = impl->device->texture_create(format, view, images);
            if (!impl->fieldSampler.is_valid() || !impl->emptyField.is_valid())
                return fail(error, "Could not create native generated-field sampling bindings", Result::NotReady);
            auto source = godot::Ref<godot::RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(godot::RenderingDevice::SHADER_STAGE_COMPUTE, kLbComputeSource);
            const auto spirv = liberafx::godot_adapter::cachedSpirv(*impl->device, source);
            if (spirv.is_null()) {
                return fail(error, "Godot could not compile the embedded LGPK compute shader", Result::NotReady);
            }
            const auto compileError = spirv->get_stage_compile_error(godot::RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!compileError.is_empty()) {
                return fail(error, "LGPK compute shader: " + compileError, Result::NotReady);
            }
            impl->shader = impl->device->shader_create_from_spirv(spirv, "LiberaFX LGPK v1");
            if (!impl->shader.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute shader", Result::NotReady);
            }
            impl->pipeline = impl->device->compute_pipeline_create(impl->shader);
            if (!impl->pipeline.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute pipeline", Result::NotReady);
            }
            auto publishSourceObject = Ref<RDShaderSource>{};
            publishSourceObject.instantiate();
            publishSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, kLbPublishSource);
            const auto publishSpirv = liberafx::godot_adapter::cachedSpirv(*impl->device, publishSourceObject);
            if (publishSpirv.is_null() || !publishSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile GPU particle presentation", Result::NotReady);
            }
            impl->publishShader = impl->device->shader_create_from_spirv(publishSpirv, "LiberaFX GPU particle presentation");
            if (!impl->publishShader.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation shader", Result::NotReady);
            }
            impl->publishPipeline = impl->device->compute_pipeline_create(impl->publishShader);
            if (!impl->publishPipeline.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation pipeline", Result::NotReady);
            }
            auto renderSourceObject = Ref<RDShaderSource>{};
            renderSourceObject.instantiate();
            renderSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, kLbRenderGraphSource);
            const auto renderSpirv = liberafx::godot_adapter::cachedSpirv(*impl->device, renderSourceObject);
            if (renderSpirv.is_null() || !renderSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile the GPU Render Graph shader" + (renderSpirv.is_null() ? String{} :
                    ": " + renderSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
            }
            impl->renderShader = impl->device->shader_create_from_spirv(renderSpirv, "LiberaFX GPU Render Graph");
            impl->renderPipeline = impl->renderShader.is_valid() ? impl->device->compute_pipeline_create(impl->renderShader) : RID{};
            if (!impl->renderPipeline.is_valid())
            {
                return fail(error, "Godot could not create the GPU Render Graph pipeline", Result::NotReady);
            }
            auto modelSourceObject = Ref<RDShaderSource>{};
            modelSourceObject.instantiate();
            modelSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, kLbModelInstancesSource);
            const auto modelSpirv = liberafx::godot_adapter::cachedSpirv(*impl->device, modelSourceObject);
            if (modelSpirv.is_null() || !modelSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile the GPU model instance shader" + (modelSpirv.is_null() ? String{} :
                    ": " + modelSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
            }
            impl->modelShader = impl->device->shader_create_from_spirv(modelSpirv, "LiberaFX GPU model instances");
            impl->modelPipeline = impl->modelShader.is_valid() ? impl->device->compute_pipeline_create(impl->modelShader) : RID{};
            if (!impl->modelPipeline.is_valid())
            {
                return fail(error, "Godot could not create the GPU model instance pipeline", Result::NotReady);
            }
            // GPU sprites (sprite-materials.md): quad instances, and their channels' copy into a texture.
            const auto compute = [&](const char* source, const char* name, RID& shader, RID& pipeline) -> Result
            {
                auto sourceObject = Ref<RDShaderSource>{};
                sourceObject.instantiate();
                sourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, source);
                const auto spirv = liberafx::godot_adapter::cachedSpirv(*impl->device, sourceObject);
                if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
                {
                    return fail(error, String("Godot could not compile the ") + name + (spirv.is_null() ? String{} :
                        ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
                }
                shader = impl->device->shader_create_from_spirv(spirv, String("LiberaFX ") + name);
                pipeline = shader.is_valid() ? impl->device->compute_pipeline_create(shader) : RID{};
                return pipeline.is_valid() ? Result::Ok : fail(error, String("Godot could not create the ") + name, Result::NotReady);
            };
            auto created = compute(kLbSpriteInstancesSource, "GPU sprite instance shader", impl->spriteShader, impl->spritePipeline);
            if (created == Result::Ok)
                created = compute(kLbSpriteChannelsSource, "GPU sprite channel shader", impl->channelShader, impl->channelPipeline);
            if (created != Result::Ok) return created;
            for (auto& standIn : impl->standIns)
            {
                auto zero = PackedByteArray{};
                zero.resize(32);
                zero.fill(0);
                standIn = impl->device->storage_buffer_create(32, zero);
                if (!standIn.is_valid())
                {
                    return fail(error, "Could not create GPU particle stand-in buffers", Result::NotReady);
                }
            }
            const auto hasTopologies = [](const std::vector<EmitterConfig>& configs) {
                return std::any_of(configs.begin(), configs.end(), [](const auto& config) { return !config.topologyDraws.empty(); });
            };
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), [](const auto& emitter) { return !emitter.topologyDraws.empty(); }) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) { return hasTopologies(definition.emitters); }))
            {
                result = impl->topologyPipelines.create(*impl->device, error);
                if (result != Result::Ok) return result;
            }
            const auto hasMetaballs = [](const std::vector<EmitterConfig>& configs) {
                return std::any_of(configs.begin(), configs.end(), [](const auto& config) { return config.metaball; });
            };
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), [](const auto& emitter) { return emitter.metaball; }) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) { return hasMetaballs(definition.emitters); }))
            {
                result = impl->metaballPipelines.create(*impl->device, error);
                if (result != Result::Ok) return result;
            }
            const auto constrained = [](const EmitterConfig& config) { return config.constraints.enabled; };
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), constrained) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) {
                    return std::any_of(definition.emitters.begin(), definition.emitters.end(), constrained); }))
                if (result = impl->constraintPipelines.create(*impl->device, error); result != Result::Ok) return result;
            const auto sorts = [](const EmitterConfig& config) { return config.sortMode != 0; }; // #168
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), sorts) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) {
                    return std::any_of(definition.emitters.begin(), definition.emitters.end(), sorts); }))
                if (result = impl->sortPipelines.create(*impl->device, error); result != Result::Ok) return result;
            const auto instanced = [](const EmitterConfig& config) { return !config.decal && !config.metaball; }; // #295
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), instanced) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) {
                    return std::any_of(definition.emitters.begin(), definition.emitters.end(), instanced); }))
                if (result = impl->livePipelines.create(*impl->device, error); result != Result::Ok) return result;
            const auto hasFieldSources = [](const std::vector<EmitterConfig>& configs) {
                return std::any_of(configs.begin(), configs.end(), [](const auto& config) { return !config.fieldSource.tags.empty(); });
            };
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), [](const auto& emitter) { return !emitter.fieldSource.tags.empty(); }) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) { return hasFieldSources(definition.emitters); }))
            {
                result = impl->fieldReducePipeline.create(*impl->device, error);
                if (result != Result::Ok) return result;
            }
            const auto feedsParticleFields = [](const EmitterConfig& config) { return !config.particleFields.empty(); };
            if (std::any_of(impl->emitters.begin(), impl->emitters.end(), feedsParticleFields) ||
                std::any_of(impl->templates.begin(), impl->templates.end(), [&](const auto& definition) {
                    return std::any_of(definition.emitters.begin(), definition.emitters.end(), feedsParticleFields); }))
                if (result = impl->fieldGatherPipeline.create(*impl->device, error); result != Result::Ok) return result;
            result = preparePointSetPipelines(*impl->device, impl->pointSetPipelines, impl->emitters, impl->templates, error);
            if (result != Result::Ok) return result;
            impl->eventSpawnPipeline.fieldSampler = impl->fieldSampler; // #212
            impl->eventSpawnPipeline.emptyField = impl->emptyField;
            impl->eventSpawnPipeline.standIns = &impl->standIns;
            result = prepareEventSpawnPipeline(*impl->device, impl->eventSpawnPipeline, impl->emitters, impl->templates, error);
            if (result != Result::Ok) return result;
            if (package.fixedStepRate != 0) // #250: GPU particles drawn between their last two steps
                if (result = impl->blendPipeline.create(*impl->device, error); result != Result::Ok) return result;
            if (impl->parameters.resize(kLbPushConstantBytes) != godot::OK) {
                return fail(error, "Could not allocate LGPK dispatch uniforms", Result::InsufficientWork);
            }
            auto flowBytes = std::uint64_t{};
            for (auto& definition : impl->templates) {
                definition.flowBindings.resize(definition.emitters.size());
                for (auto index = std::size_t{}; index < definition.emitters.size(); ++index) {
                    result = uploadFlowMaps(*impl->device, definition.emitters[index], definition.flowBindings[index],
                        impl->flowTextures, flowBytes, error);
                    if (result != Result::Ok) {
                        return result;
                    }
                }
            }
            for (auto& emitter : impl->emitters) {
                impl->activeCapacity += emitter.capacity;
                result = uploadFlowMaps(*impl->device, emitter, emitter.flowMaps,
                    impl->flowTextures, flowBytes, error);
                if (result == Result::Ok) {
                    result = setupEmitter(*impl->device, impl->shader, impl->publishShader, impl->publishPipeline,
                        impl->fieldSampler, impl->emptyField, impl->renderShader, impl->standIns, emitter, error);
                }
                if (result == Result::Ok) {
                    result = setupTopologies(*impl->device, impl->topologyPipelines, emitter.particles, emitter.capacity,
                        emitter.topologyDraws, emitter.topologies, error);
                }
                if (result == Result::Ok && emitter.metaball) {
                    result = setupMetaball(*impl->device, impl->metaballPipelines, emitter.drawParticles(), emitter.renderOutputs,
                        emitter.metaballMaxGridResolution, emitter.metaballSurface, error);
                }
                if (result == Result::Ok && emitter.constraints.enabled) {
                    result = setupConstraints(*impl->device, impl->constraintPipelines, emitter.particles, emitter.customStorage,
                        emitter.capacity, emitter.constraintSolver, error);
                }
                if (result == Result::Ok) {
                    result = setupFieldReadback(*impl->device, impl->fieldReducePipeline, emitter.particles,
                        emitter.fieldSource, emitter.fieldReadback, error);
                }
                if (result == Result::Ok) {
                    result = setupParticleFields(*impl->device, impl->fieldGatherPipeline, emitter.particles, emitter.customStorage,
                        emitter.particleFields, emitter.particleGathers, error);
                }
                if (result == Result::Ok) result = setupPointSetPublishes(*impl->device, impl->pointSetPipelines, emitter, error);
                if (result != Result::Ok) {
                    return result;
                }
            }
            return Result::Ok;
        }, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    out = std::unique_ptr<PackageGpuRenderer>(new PackageGpuRenderer(std::move(impl)));
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
