// PackageGpuRenderer: creation from a package, attachment, events and the per-frame advance.
#include "liberafx/host/LbFrameInputs.h"
#include "LiberaFxGodotGpuSpatial.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/LbWorldFieldPack.h"
#include "LiberaFxGodotCameraProjection.h"
#include <array>

namespace liberafx::godot_adapter {

PackageGpuRenderer::PackageGpuRenderer(std::shared_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

PackageGpuRenderer::~PackageGpuRenderer()
{
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    if (spatialControl_)
    {
        spatialControl_->cancelled = true;
        if (spatialControl_->session)
        {
            spatialControl_->session->revoke(); // No engine calls/reentry while cancelling.
        }
        if (!spatialControl_->busy)
        {
            spatialControl_->session.reset();
        }
        // An in-flight private call pins the control/Impl and tears down its
        // session at the outermost boundary, never on a deleted owner's stack.
        spatialControl_.reset();
    }
#endif
    impl_->stop();
}


auto PackageGpuRenderer::drawBindings(const std::array<std::uint8_t, 16>& container) const
    -> const std::vector<GeneratedGpuDrawTexture>&
{
    if (container == NodeId{})
    {
        return impl_->drawBindings;
    }
    for (const auto& definition : impl_->templates)
    {
        if (definition.containerId == container)
        {
            return definition.drawBindings;
        }
    }
    static const auto empty = std::vector<GeneratedGpuDrawTexture>{};
    return empty;
}

auto PackageGpuRenderer::outputTexture(const std::array<std::uint8_t, 16>& producer,
    const std::array<std::uint8_t, 16>& container, const std::uint64_t instance,
    const gpu_payload::GeneratedOutput output) const -> godot::Ref<godot::Texture2D>
{
    using gpu_payload::GeneratedOutput;
    if (!impl_->fluids || (output != GeneratedOutput::Dye && output != GeneratedOutput::Field && output != GeneratedOutput::Color))
    {
        return {};
    }
    return impl_->fluids->outputTexture(producer, container, instance,
        output == GeneratedOutput::Field, output == GeneratedOutput::Color);
}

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
                // #175 a decal: the built-in soft disc, or the textures of a bound Engine Material (BaseMaterial3D).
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
            const auto spirv = impl->device->shader_compile_spirv_from_source(source);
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
            const auto publishSpirv = impl->device->shader_compile_spirv_from_source(publishSourceObject);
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
            const auto renderSpirv = impl->device->shader_compile_spirv_from_source(renderSourceObject);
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
            const auto modelSpirv = impl->device->shader_compile_spirv_from_source(modelSourceObject);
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
                const auto spirv = impl->device->shader_compile_spirv_from_source(sourceObject);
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
                    result = setupMetaball(*impl->device, impl->metaballPipelines, emitter.particles, emitter.renderOutputs,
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

auto PackageGpuRenderer::Impl::attachEmitter(godot::Node3D& root, Emitter& emitter, String& error) -> Result
{
        if (emitter.privateValidation || emitter.particleReceipt.is_valid() || emitter.writeSealed ||
            emitter.sourceTicket.origin)
        {
            return fail(error, "Selected GPU spatial draw requires final scene-consumer tracking and a host clock transaction; attachment rejected",
                Result::NotReady);
        }
        auto& resourceOwner = emitter.particleResources();
        if (emitter.decal)
        {
            // #175 a GPU Decal Renderer: no draw node; Decal nodes under root follow the read-back rows.
            attachGpuDecals(emitter);
            attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
            return Result::Ok;
        }
        if (emitter.metaball)
        {
            // A GPU Metaball Renderer: the surface the metaball kernels write, drawn by index from the
            // published image with the built-in default (lit vertex colour), a Procedural Material (its
            // program bound by bindProceduralMaterials) or an Engine Material whose shader fetches the
            // vertices with shaders/libera_metaball.gdshaderinc (a copy, with its bound parameters). An
            // Engine Material without that include cannot draw the surface: the built-in default draws
            // it and Godot warns once (docs: engine-differences.md).
            auto material = godot::Ref<godot::ShaderMaterial>{};
            if (emitter.spriteMaterial.kind == sprites::MaterialKind::Procedural)
            {
                material.instantiate();
                material->set_shader(metaball_shaders::proceduralGpuShader(false, true));
            }
            else if (emitter.spriteMaterial.kind == sprites::MaterialKind::Engine && emitter.spriteMaterial.engine.is_valid())
            {
                const auto engine = sprites::makeMaterial(emitter.spriteMaterial);
                if (metaball_shaders::fetchesGpuSurface(engine))
                {
                    material = godot::Ref<godot::ShaderMaterial>(godot::Object::cast_to<godot::ShaderMaterial>(engine.ptr()));
                }
                else
                {
                    static auto warned = false; // main thread only (attachment)
                    if (!warned)
                        godot::UtilityFunctions::push_warning("LiberaFX: a GPU Metaball Renderer's Engine Material must be a "
                            "ShaderMaterial whose spatial shader includes res://addons/liberafx/shaders/libera_metaball.gdshaderinc "
                            "and calls LIBERA_METABALL_VERTEX; the surface draws with the built-in default metaball material.");
                    warned = true;
                }
            }
            if (material.is_null())
            {
                material.instantiate();
                material->set_shader(metaball_shaders::defaultGpuShader());
            }
            resourceOwner.material = material;
            resourceOwner.visualId = attachMetaball(root, material, resourceOwner.metaballSurface);
            attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
            hideSkippedDraw(emitter, resourceOwner.visualId);
            return Result::Ok;
        }
        if (emitter.model)
        {
            // A GPU Model Renderer: the model's MultiMesh (with its own materials), whose GPU buffer the
            // instance kernel writes each frame. Transform3D + custom data (the Render Graph colour,
            // INSTANCE_CUSTOM); all-zero rows until then (and for dead slots) draw nothing.
            resourceOwner.multiMesh.instantiate();
            resourceOwner.multiMesh->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
            resourceOwner.multiMesh->set_use_colors(false);
            resourceOwner.multiMesh->set_use_custom_data(true);
            resourceOwner.multiMesh->set_instance_count(emitter.capacity);
            const auto materials = prepareGpuModelInputMaterials(emitter);
            if (materials != Result::Ok)
            {
                return fail(error, "Could not prepare the GPU model's driven material inputs", materials);
            }
            if (emitter.proceduralModel.empty())
                resourceOwner.multiMesh->set_mesh(emitter.modelInputMesh.is_valid() ? emitter.modelInputMesh : emitter.modelMesh);
            auto zero = godot::PackedFloat32Array{};
            zero.resize(static_cast<int64_t>(emitter.capacity) * 16);
            zero.fill(0.0f);
            resourceOwner.multiMesh->set_buffer(zero);
            resourceOwner.multiMesh->set_visible_instance_count(emitter.capacity);
            resourceOwner.multiMesh->set_custom_aabb(gpuDrawBounds(unitsPerMetreOf(emitter)));
            auto* node = memnew(godot::MultiMeshInstance3D);
            node->set_as_top_level(true); // host world under the basis: never the owner's transform
            node->set_multimesh(resourceOwner.multiMesh);
            if (!emitter.proceduralModel.empty())
            {
                // #181: the scope's Procedural Model (its mesh set by bindProceduralMaterials), coloured by its
                // Procedural Material or white, times the Render Graph colour (INSTANCE_CUSTOM).
                auto material = godot::Ref<godot::ShaderMaterial>{};
                material.instantiate();
                material->set_shader(sprites::proceduralModelShader(false, true));
                resourceOwner.material = material;
                node->set_material_override(material);
            }
            if (auto* server = godot::RenderingServer::get_singleton())
                server->instance_set_ignore_culling(node->get_instance(), true);
            resourceOwner.visualId = node->get_instance_id();
            root.add_child(node);
            attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
            hideSkippedDraw(emitter, resourceOwner.visualId);
            return Result::Ok;
        }
        // A GPU Sprite Renderer (sprite-materials.md): a MultiMesh of the built-in unit quad drawn with the
        // sprite's material; capacity x parts instances whose GPU buffer the sprite instance kernel writes
        // (Transform3D + INSTANCE_CUSTOM = color), channels 4-19 in the material's data texture.
        auto material = godot::Ref<godot::ShaderMaterial>(makeSpriteMaterial(emitter));
        if (material.is_null())
        {
            return fail(error, "A GPU sprite material must be a ShaderMaterial using the Libera sprite include", Result::InvalidArgument);
        }
        resourceOwner.material = material;
        resourceOwner.outputTexture.instantiate();
        resourceOwner.outputTexture->set_texture_rd_rid(resourceOwner.output);
        material->set_shader_parameter("particle_state", resourceOwner.outputTexture);
        material->set_shader_parameter("particle_state_columns", static_cast<int>(emitter.presentationColumns));
        material->set_shader_parameter("particle_state_stride", static_cast<int>(emitter.presentationStride));
        material->set_shader_parameter("particle_custom_stride", static_cast<int>(emitter.customFloatStride));
        resourceOwner.spriteChannelTexture.instantiate();
        resourceOwner.spriteChannelTexture->set_texture_rd_rid(resourceOwner.spriteChannels);
        material->set_shader_parameter("libera_sprite_data", resourceOwner.spriteChannelTexture);
        if (resourceOwner.particleSort.slotImage.is_valid())
        {
            resourceOwner.particleSort.slotTexture.instantiate();
            resourceOwner.particleSort.slotTexture->set_texture_rd_rid(resourceOwner.particleSort.slotImage);
            material->set_shader_parameter("libera_slots", resourceOwner.particleSort.slotTexture);
            material->set_shader_parameter("libera_sorted", resourceOwner.particleSort.size != 0);
        }
        const auto instances = emitter.capacity * spriteParts(emitter);
        auto quad = godot::Ref<godot::QuadMesh>{};
        quad.instantiate();
        quad->set_size(godot::Vector2(1, 1));
        quad->set_material(material);
        resourceOwner.multiMesh.instantiate();
        resourceOwner.multiMesh->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        resourceOwner.multiMesh->set_use_colors(false);
        resourceOwner.multiMesh->set_use_custom_data(true);
        resourceOwner.multiMesh->set_instance_count(static_cast<std::int32_t>(std::max(1u, instances)));
        resourceOwner.multiMesh->set_mesh(quad);
        auto zero = godot::PackedFloat32Array{};
        zero.resize(static_cast<int64_t>(std::max(1u, instances)) * 16);
        zero.fill(0.0f);
        resourceOwner.multiMesh->set_buffer(zero);
        resourceOwner.multiMesh->set_visible_instance_count(static_cast<std::int32_t>(instances));
        resourceOwner.multiMesh->set_custom_aabb(gpuDrawBounds(unitsPerMetreOf(emitter)));
        auto* node = memnew(godot::MultiMeshInstance3D);
        node->set_as_top_level(true); // host world under the basis: never the owner's transform
        node->set_multimesh(resourceOwner.multiMesh);
        node->set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        // The GPU owns particle positions; no CPU readback is used to recompute bounds.
        if (auto* server = godot::RenderingServer::get_singleton())
        {
            server->instance_set_ignore_culling(node->get_instance(), true);
        }
        resourceOwner.visualId = node->get_instance_id();
        root.add_child(node);
        attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
        hideSkippedDraw(emitter, resourceOwner.visualId);
        return Result::Ok;
}

auto PackageGpuRenderer::attach(godot::Node& owner, godot::String& error) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || !owner.is_inside_tree() ||
        impl_->rootId != 0) {
        return fail(error, "GPU playback requires an active scene owner on Godot's main thread",
            Result::NotReady);
    }
    if (impl_->device != nullptr) {
        auto* root = memnew(godot::Node3D);
        root->set_name("LiberaFxGpuRoot");
        for (auto& emitter : impl_->emitters) {
            const auto result = Impl::attachEmitter(*root, emitter, error);
            if (result != Result::Ok)
            {
                memdelete(root);
                return result;
            }
        }
        const auto rootId = root->get_instance_id();
        owner.add_child(root, true);
        auto* attached = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId));
        if (!attached || attached->get_parent() != &owner) {
            if (attached) {
                attached->hide();
                attached->queue_free();
            }
            return fail(error, "Godot could not attach the GPU billboard nodes", Result::NotReady);
        }
        impl_->rootId = rootId;
    }
    if (impl_->fluids && !impl_->fluids->isEmpty()) {
        const auto result = impl_->fluids->attach(owner, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    if (impl_->volumes && !impl_->volumes->isEmpty()) return impl_->volumes->attach(owner, error);
    return Result::Ok;
}

auto PackageGpuRenderer::handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result
{
    error = godot::String{};
    auto containerId = NodeId{};
    std::copy_n(event.containerId, containerId.size(), containerId.data());
    auto matches = [&](const Emitter& emitter) {
        return emitter.instanceId == event.instanceId && emitter.containerId == containerId;
    };
    if (event.kind == SpawnableHostEventKind::Spawn) {
        if (event.instanceId != 0) impl_->lineage.push_back({containerId, event.instanceId, event.parentInstanceId});
        if (impl_->fluids)
        {
            const auto result = impl_->fluids->handleEvent(event, error);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        if (impl_->volumes)
        {
            const auto result = impl_->volumes->handleEvent(event, error);
            if (result != Result::Ok) return result;
        }
        auto definition = std::find_if(impl_->templates.begin(), impl_->templates.end(),
            [&](const auto& item) { return item.containerId == containerId; });
        if (definition != impl_->templates.end() && !definition->emitters.empty()) {
            auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(impl_->rootId));
            if (!root || event.instanceId == 0 || !std::isfinite(event.time) ||
                std::any_of(impl_->emitters.begin(), impl_->emitters.end(), matches)) {
                return fail(error, "Invalid GPU child scope");
            }
            auto capacity = impl_->activeCapacity;
            for (const auto& source : definition->emitters) {
                if (source.capacity > kLbMaxParticles - capacity) {
                    return fail(error, "Active Godot GPU particle capacity exceeds 1000000",
                        Result::InsufficientWork);
                }
                capacity += source.capacity;
            }
            if (definition->flowBindings.size() != definition->emitters.size())
            {
                return fail(error, "GPU child FlowMap bindings are not initialized", Result::NotReady);
            }
            // Until the complete child scope is ready, local move-only owners
            // clean up partial setup (including earlier emitters) on any return.
            // Local Field: this scope, then the ancestor scopes reached through the parent instances.
            auto scopes = std::vector<std::pair<NodeId, std::uint64_t>>{{containerId, event.instanceId}};
            auto parent = event.parentInstanceId;
            for (const auto& container : definition->parentScopes)
            {
                if (container == NodeId{}) { scopes.push_back({container, 0}); break; }
                scopes.push_back({container, parent});
                const auto found = std::find_if(impl_->lineage.begin(), impl_->lineage.end(),
                    [&](const auto& item) { return item.container == container && item.instance == parent; });
                if (found == impl_->lineage.end()) break;
                parent = found->parent;
            }
            auto children = std::vector<Emitter>{};
            children.reserve(definition->emitters.size());
            impl_->emitters.reserve(impl_->emitters.size() + definition->emitters.size());
            for (auto index = std::size_t{}; index < definition->emitters.size(); ++index) {
                const auto& source = definition->emitters[index];
                children.push_back(impl_->makeEmitter(source));
                auto& emitter = children.back();
                emitter.flowMaps = definition->flowBindings[index];
                emitter.containerId = containerId;
                emitter.instanceId = event.instanceId;
                emitter.startTime = event.time;
                auto resolved = resolveGeneratedEmitterTextures(emitter, impl_->fluids.get(), impl_->volumes.get(), error, scopes);
                if (resolved != Result::Ok)
                {
                    return resolved;
                }
                emitter.seed = static_cast<std::uint32_t>(event.seed); // #213: the instance seed Core published
                auto result = impl_->runOnRenderThread([&]() {
                    const auto setup = setupEmitter(*impl_->device, impl_->shader, impl_->publishShader,
                        impl_->publishPipeline, impl_->fieldSampler, impl_->emptyField, impl_->renderShader, impl_->standIns, emitter, error);
                    auto topologies = setup != Result::Ok ? setup : setupTopologies(*impl_->device, impl_->topologyPipelines,
                        emitter.particles, emitter.capacity, emitter.topologyDraws, emitter.topologies, error);
                    if (topologies == Result::Ok && emitter.metaball)
                        topologies = setupMetaball(*impl_->device, impl_->metaballPipelines, emitter.particles, emitter.renderOutputs,
                            emitter.metaballMaxGridResolution, emitter.metaballSurface, error);
                    if (topologies == Result::Ok && emitter.constraints.enabled)
                        topologies = setupConstraints(*impl_->device, impl_->constraintPipelines, emitter.particles,
                            emitter.customStorage, emitter.capacity, emitter.constraintSolver, error);
                    if (topologies == Result::Ok)
                        topologies = setupFieldReadback(*impl_->device, impl_->fieldReducePipeline,
                            emitter.particles, emitter.fieldSource, emitter.fieldReadback, error);
                    if (topologies == Result::Ok)
                        topologies = setupParticleFields(*impl_->device, impl_->fieldGatherPipeline,
                            emitter.particles, emitter.customStorage, emitter.particleFields, emitter.particleGathers, error);
                    return topologies != Result::Ok ? topologies : setupPointSetPublishes(*impl_->device, impl_->pointSetPipelines, emitter, error);
                }, error);
                if (result != Result::Ok) {
                    return result;
                }
                result = Impl::attachEmitter(*root, emitter, error);
                if (result != Result::Ok)
                {
                    return result;
                }
            }
            for (auto& emitter : children)
            {
                impl_->emitters.push_back(std::move(emitter));
            }
            impl_->activeCapacity = capacity;
        }
    } else if (event.kind == SpawnableHostEventKind::Stop ||
        event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated) {
        auto all = event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0;
        impl_->lineage.erase(std::remove_if(impl_->lineage.begin(), impl_->lineage.end(), [&](const auto& item) {
            return all || (item.container == containerId && item.instance == event.instanceId);
        }), impl_->lineage.end());
        auto retired = std::remove_if(impl_->emitters.begin(), impl_->emitters.end(), [&](auto& emitter) {
            if (!all && !matches(emitter)) {
                return false;
            }
            impl_->activeCapacity -= emitter.capacity;
            impl_->release(emitter);
            return true;
        });
        impl_->emitters.erase(retired, impl_->emitters.end());
    }
    if (event.kind == SpawnableHostEventKind::Spawn) return Result::Ok;
    if (impl_->volumes)
    {
        const auto result = impl_->volumes->handleEvent(event, error);
        if (result != Result::Ok) return result;
    }
    return impl_->fluids ? impl_->fluids->handleEvent(event, error) : Result::Ok;
}

auto PackageGpuRenderer::bindProceduralMaterials(ProceduralPackageRenderer& procedural) -> Result
{
    for (auto& emitter : impl_->emitters)
    {
        // #181: a GPU ribbon's Procedural Material: the strip samples its texture in this scope (white until it has one).
        auto& topologies = emitter.particleResources().topologies;
        for (auto index = std::size_t{}; index < emitter.topologyDraws.size() && index < topologies.size(); ++index)
        {
            const auto& draw = emitter.topologyDraws[index];
            if (draw.materialChoice.kind != sprites::MaterialKind::Procedural || topologies[index].material.is_null()) continue;
            auto texture = godot::Ref<godot::Texture2D>{};
            auto blend = 0;
            auto doubleSided = true;
            auto emission = 1.0f;
            if (procedural.resolveResourceTexture(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                    emitter.instanceId, draw.materialChoice.procedural, texture, blend, doubleSided, emission) && texture.is_valid())
                topologies[index].material->set_shader_parameter("topology_texture", texture);
        }
    }
    for (auto& emitter : impl_->emitters)
    {
        // #181: a GPU Model Renderer's Procedural Model: this scope's mesh, its pivot moved to the instance origin.
        if (emitter.model && !emitter.proceduralModel.empty() && emitter.material.is_valid())
        {
            auto& resourceOwner = emitter.particleResources();
            auto mesh = godot::Ref<godot::Mesh>{};
            auto pivot = godot::Vector3{};
            if (!procedural.resolveModelMesh(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                    emitter.instanceId, emitter.proceduralModel, mesh, pivot) || mesh.is_null())
            {
                godot::UtilityFunctions::push_error(godot::String("GPU Procedural Model is unavailable in this scope: ") + emitter.proceduralModel.c_str());
                return Result::InvalidBinary;
            }
            if (resourceOwner.multiMesh.is_valid() && resourceOwner.multiMesh->get_mesh() != mesh)
                resourceOwner.multiMesh->set_mesh(mesh);
            emitter.material->set_shader_parameter("libera_pivot", pivot);
            if (emitter.proceduralMaterial.empty()) continue;
        }
        if (emitter.proceduralMaterial.empty() || emitter.material.is_null())
        {
            continue;
        }
        emitter.scopeEpoch->invalidate();
        // A procedural sprite blends as its material says.
        auto blend = 0;
        auto doubleSided = true;
        if (procedural.resolveMaterialFormat(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, blend, doubleSided))
        {
            const auto shader = emitter.metaball ? metaball_shaders::proceduralGpuShader(blend == 1, doubleSided)
                : emitter.model ? sprites::proceduralModelShader(blend == 1, doubleSided) : makeSpriteProceduralShader(blend == 1);
            if (emitter.material->get_shader() != shader) emitter.material->set_shader(shader);
        }
        if (!procedural.bindMaterial(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, emitter.material))
        {
            godot::UtilityFunctions::push_error(godot::String("GPU Procedural Material is unavailable in this scope: ") + emitter.proceduralMaterial.c_str());
            return Result::InvalidBinary;
        }
    }
    return Result::Ok;
}
auto PackageGpuRenderer::advance(SpawnableHost& host, double elapsed, double delta,
    godot::String& error, double spawnPerSecond, int fixedStep) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() ||
        (!impl_->emitters.empty() &&
            (impl_->rootId == 0 || !godot::ObjectDB::get_instance(impl_->rootId)))) {
        return fail(error, "GPU renderer is not attached on Godot's main thread", Result::NotReady);
    }
    if (!std::isfinite(elapsed) || elapsed < 0 || elapsed > std::numeric_limits<float>::max() ||
        !std::isfinite(delta) || delta < 0 || delta > std::numeric_limits<float>::max() ||
        !std::isfinite(spawnPerSecond) || spawnPerSecond < 0) {
        return fail(error, "Invalid GPU playback time, delta or spawn rate", Result::InvalidArgument);
    }
    if (host.rootFinished()) {
        return Result::Ok;
    }
    // #147: this call's inputs are the fixed step's; the host records them from the advance after the first watch.
    const auto fixed = host.fixedStepInfo().stepSeconds > 0;
    for (auto& emitter : impl_->emitters)
    {
        emitter.inputStep = fixedStep;
        if (fixed)
            if (const auto watched = watchFixedStepInputs(emitter, host); watched != Result::Ok)
                return fail(error, "Could not watch the fixed-step GPU inputs", watched);
    }
    // Core's rule (host::scopeEmissionWindow, #139): births are limited to the part of
    // [previous, current] before the host emission end; a step that starts at or
    // after it neither samples emission inputs nor emits. Released child scopes
    // whose Stop is still queued are treated as already ended.
    for (auto& emitter : impl_->emitters)
    {
        emitter.epoch->invalidate();
        emitter.scopeEpoch->invalidate();
        auto scope = SpawnableScope{};
        if (emitter.instanceId != 0) {
            scope.kind = SpawnableScopeKind::Instance;
            std::copy(emitter.containerId.begin(), emitter.containerId.end(), scope.containerId);
            scope.instanceId = emitter.instanceId;
        }
        auto window = host::EmissionWindow{};
        const auto endResult = host::scopeEmissionWindow(host, scope, elapsed - delta, emitter.startTime, elapsed, window);
        if (endResult != Result::Ok)
            return fail(error, "Could not read GPU scope emission end", endResult);
        emitter.emissionOpen = window.open;
        emitter.emissionSeconds = window.seconds;
        if (!emitter.emissionOpen) emitter.pendingBurst = 0;
    }
    // #231 (quality-lod.md §8.1): GPU Particles set to Stop and off at the host's tier; the dispatch skips them.
    auto stopping = false;
    for (auto& emitter : impl_->emitters)
    {
        const auto stopped = host.gpuSystemStopped(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
            emitter.nodeId.data());
        if (stopped && !emitter.qualityStopped) stopping = true;
        emitter.qualityStopped = stopped;
    }
    for (auto& emitter : impl_->emitters)
    {
        const auto inputs = updateGpuModelInputs(emitter, host);
        if (inputs != Result::Ok)
        {
            return fail(error, "Could not read a GPU model's material input source", inputs);
        }
    }
    for (auto& emitter : impl_->emitters)
    {
        if (emitter.dynamicSpawnRate && emitter.emissionOpen) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = readEmitterValue(emitter, host, emitter.spawnRateNode, values, width);
            if (result != Result::Ok || emitter.spawnRateComponent >= width)
                return fail(error, "Could not read GPU spawn rate", Result::InvalidValueType);
            const auto rate = values[emitter.spawnRateComponent];
            if (!std::isfinite(rate)) return fail(error, "GPU spawn rate is not finite", Result::NonFinite);
            if (rate < 0 || rate > 1000000) return fail(error, "GPU spawn rate is outside 0..1000000", Result::InvalidArgument);
            emitter.sampledSpawnRate = rate;
        }
    }
    if (impl_->fluids)
    {
        const auto result = impl_->fluids->advance(host, elapsed, delta, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    if (impl_->volumes)
    {
        const auto result = impl_->volumes->advance(host, elapsed, delta, error);
        if (result != Result::Ok) return result;
    }
    if (impl_->emitters.empty()) {
        return impl_->handOffFieldSources(host, error); // fluids alone can be World Field sources
    }
    auto* root = Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->rootId));
    const auto quality = host.hostQuality();
    placeSortedDraws(impl_->emitters, root, host.coordinateBasis(), // sort-order.md, bounds.md: before any geometry
        lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    impl_->decideVisibility(root); // #135: which emitters build render data this frame
    for (auto& emitter : impl_->emitters)
    {
        auto consumer = Transform3D{};
        const auto presented = publishParticles(emitter, host, error, &consumer);
        if (presented != Result::Ok) return presented;
        const auto mapped = updateFieldMappings(emitter, impl_->fluids.get(), impl_->volumes.get(), root, consumer, error);
        if (mapped != Result::Ok) return mapped;
        const auto viewed = updateRenderView(emitter, host, root, elapsed, error);
        if (viewed != Result::Ok) return viewed;
        // W6-1/W8: the World Fields this scope reads, as of this frame's native advance.
        auto& resourceOwner = emitter.particleResources();
        auto scope = SpawnableScope{};
        if (emitter.instanceId != 0)
        {
            scope.kind = SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, emitter.containerId.data(), 16);
            scope.instanceId = emitter.instanceId;
        }
        const std::uint32_t* words = nullptr;
        auto wordCount = std::size_t{};
        const auto fields = host.worldFieldGpuData(scope, words, wordCount);
        if (fields == Result::InvalidHandle || wordCount == 0) resourceOwner.worldFieldWords = 0;
        else if (fields != Result::Ok || wordCount > (1u << 26)) return fail(error, "Cannot read the World Fields of GPU particles", fields);
        else
        {
            if (resourceOwner.worldFieldBytes.size() < static_cast<std::int64_t>(wordCount * 4) &&
                resourceOwner.worldFieldBytes.resize(static_cast<std::int64_t>(wordCount * 4)) != OK)
                return fail(error, "Could not stage World Fields", Result::InsufficientWork);
            std::memcpy(resourceOwner.worldFieldBytes.ptrw(), words, wordCount * 4);
            // #92: this system samples in its simulation space, mapped by its Draw Matrix as rendering.
            auto draw = std::array<double, 16>{};
            for (auto index = 0; index < 16; ++index) draw[index] = emitter.renderRows[16 + index];
            if (!liberafx::world_field_pack::setConsumerMatrix(reinterpret_cast<std::uint32_t*>(resourceOwner.worldFieldBytes.ptrw()),
                    wordCount, draw.data()))
                return fail(error, "A GPU Draw Matrix cannot map World Fields (singular or not finite)", Result::InvalidArgument);
            resourceOwner.worldFieldWords = static_cast<std::uint32_t>(wordCount);
        }
    }
    const auto fieldSources = impl_->handOffFieldSources(host, error);
    if (fieldSources != Result::Ok) return fieldSources;
    // Presentation: the Render Graph, then the model / sprite instance kernels that write the MultiMesh
    // buffers (sprite-materials.md), then the published particle texture.
    const auto present = [this, &error](RenderingDevice& device) -> Result {
        for (auto& emitter : impl_->emitters)
        {
            // #135: not in view: the simulation ran; skip the Render Graph and instance writes (the last instances
            // stay), but keep publishing the particle state that other consumers read.
            if (!emitter.buildRender)
            {
                if (!publishParticleTexture(device, impl_->publishPipeline, emitter))
                    return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
                continue;
            }
            if (!recordRenderGraph(device, impl_->renderPipeline, emitter))
            {
                return fail(error, "Could not evaluate the GPU Render Graph", Result::NotReady);
            }
            if (emitter.decal && !recordGpuDecalReadback(device, emitter)) // #175
                return fail(error, "Could not read back the GPU decal rows", Result::NotReady);
            // #181: GPU ribbons with an Engine Material expand their built strips for this frame's camera.
            if (!recordTopologySurfaces(device, impl_->topologyPipelines, emitter.topologyDraws, emitter.particleResources().topologies))
            {
                return fail(error, "Could not expand the GPU ribbon surfaces", Result::NotReady);
            }
            if (emitter.metaball)
            {
                auto frame = GpuMetaballFrame{};
                frame.capacity = emitter.capacity;
                frame.outputStride = emitter.renderStride;
                for (auto slot = 0u; slot < 4u; ++slot) frame.slots[slot] = emitter.renderSlots[slot];
                frame.isoLevel = emitter.metaballIsoLevel;
                frame.voxelSize = emitter.metaballVoxelSize;
                frame.maxGridResolution = static_cast<std::uint32_t>(emitter.metaballMaxGridResolution);
                // Render Graph positions are in effect world (the Draw Matrix applied); the basis maps them to the host.
                frame.rows = anchoredRows(emitter); // relative to the sort anchor, where the node sits
                if (!recordMetaball(device, impl_->metaballPipelines, frame, emitter.particleResources().metaballSurface))
                {
                    return fail(error, "Could not build the GPU metaball surface", Result::NotReady);
                }
            }
            if (!recordParticleSort(device, impl_->sortPipelines, emitter))
            {
                return fail(error, "Could not sort the GPU particles", Result::NotReady);
            }
            if (!recordModelInstances(device, impl_->modelShader, impl_->modelPipeline, emitter))
            {
                return fail(error, "Could not write the GPU model instances", Result::NotReady);
            }
            if (!recordSpriteInstances(device, impl_->spriteShader, impl_->spritePipeline, impl_->channelShader,
                    impl_->channelPipeline, emitter))
            {
                return fail(error, "Could not write the GPU sprite instances", Result::NotReady);
            }
            if (!publishParticleTexture(device, impl_->publishPipeline, emitter))
            {
                return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
            }
        }
        return Result::Ok;
    };
    if (delta == 0)
    {
        // #224: a zero-delta step simulates nothing, but a burst triggered at this time (the start step's t = 0
        // burst) is born now, as on Unreal and Unity: readBurstInputs only reads the trigger counters, and the full
        // inputs below read the same counters again without counting a trigger twice.
        auto burst = false;
        for (auto& emitter : impl_->emitters) {
            readBurstInputs(emitter, host);
            if (emitter.qualityStopped) emitter.pendingBurst = 0; // #231: dropped
            burst = burst || emitter.pendingBurst > 0;
        }
        if (!burst && !stopping)
        {
            // No simulation, but the instances still follow the current state and Draw Matrix: quads are
            // written by kernels, not read from the particle state by the material as billboards were.
            return impl_->runOnRenderThread([&]() -> Result { return present(*impl_->device); }, error);
        }
    }
    for (auto& emitter : impl_->emitters) {
        const auto inputs = readFrameInputs(emitter, host, error); // burst, Emitter Matrix, Owner Discontinuity
        if (inputs != Result::Ok) return inputs;
        if (emitter.qualityStopped) emitter.pendingBurst = 0; // #231: a stopped system's bursts are dropped
        // #128: the Owner Discontinuity rows travel in FieldMappings (rows 16-21), uploaded with the field rows below.
        if (!writeEffectValues(emitter))
            return fail(error, "GPU Owner Discontinuity rows are not allocated", Result::NotReady);
    }
    const auto dispatchResult = impl_->runOnRenderThread([&]() -> Result {
        auto& device = *impl_->device;
        for (auto& emitter : impl_->emitters)
        {
            auto& resourceOwner = emitter.particleResources();
            if (device.buffer_update(resourceOwner.fieldMappingStorage, 0, kLbFieldMappingBytes, resourceOwner.fieldMappingData) != OK)
            {
                return fail(error, "Could not upload generated field coordinates", Result::NotReady);
            }
            if (!uploadWorldFields(device, impl_->shader, impl_->fieldSampler, impl_->emptyField, impl_->standIns, resourceOwner))
            {
                return fail(error, "Could not upload World Fields", Result::NotReady);
            }
        }
        // #140: Point Set snapshots of the previous frame, installed into the readers' uploaded World Field data.
        if (!recordPointSetPublishes(device, impl_->pointSetPipelines, impl_->emitters))
            return fail(error, "Could not publish GPU Point Sets", Result::NotReady);
        // #175: the snapshots read the Event Points the last frame recorded; this frame's steps start from none.
        for (auto& emitter : impl_->emitters)
        {
            auto& resourceOwner = emitter.particleResources();
            emitter.eventSpawnTake = true; // #212: this frame's first step takes the installed Event Points
            if (resourceOwner.recordsEvents &&
                device.buffer_clear(resourceOwner.events, 0, emitter.capacity * 2u * kLbParticleStride) != OK)
                return fail(error, "Could not clear GPU Event Points", Result::NotReady);
        }
        // #231 (quality-lod.md §8.1): a system's first stopped frame clears every particle and its spawn carry; the clock
        // is the host's (elapsed), so it resumes empty at the effect's age without a catch-up.
        for (auto& emitter : impl_->emitters)
        {
            if (!emitter.qualityStopped || emitter.stopCleared) continue;
            if (device.buffer_clear(emitter.particleResources().particles, 0, emitter.capacity * kLbParticleStride) != OK)
                return fail(error, "Could not clear a stopped GPU system", Result::NotReady);
            emitter.remainder = 0;
            emitter.cursor = 0;
            emitter.constraintSpawnTotal = 0;
            emitter.stopCleared = true;
        }
        const auto list = device.compute_list_begin();
        if (list < 0) {
            return fail(error, "Godot could not begin LGPK compute", Result::NotReady);
        }
        device.compute_list_bind_compute_pipeline(list, impl_->pipeline);
        for (auto& emitter : impl_->emitters) {
            auto& resourceOwner = emitter.particleResources();
            emitter.qualityTier = impl_->qualityTier;
            if (emitter.qualityStopped) continue; // #231: cleared above, not simulated
            emitter.stopCleared = false;
            if (!recordParticleSimulation(device, list, emitter, resourceOwner, impl_->parameters, elapsed, delta, spawnPerSecond,
                    nullptr, nullptr, false, &impl_->constraintPipelines, impl_->pipeline, &impl_->eventSpawnPipeline))
            {
                device.compute_list_end();
                return fail(error, "Cannot mutate a sealed or retired GPU generation", Result::NotReady);
            }
        }
        device.compute_list_end();
        for (auto& emitter : impl_->emitters)
        {
            if (emitter.qualityStopped) continue; // #231
            if (!recordTopologies(device, impl_->topologyPipelines, emitter.capacity, static_cast<float>(elapsed),
                    topologyRenderFrame(emitter), emitter.topologyDraws, emitter.particleResources().topologies))
            {
                return fail(error, "Could not build GPU topologies", Result::NotReady);
            }
            // #193: the link topologies just built become the link slots the next step solves with.
            auto& owner = emitter.particleResources();
            const auto linkStep = GpuConstraintStep{emitter.capacity, emitter.customFloatStride, emitter.constraintSpawnTotal, 0.0f};
            if (!recordConstraintLinks(device, impl_->constraintPipelines, emitter.constraints, owner.constraintSolver, linkStep,
                    owner.particles, owner.customStorage, emitter.topologyDraws, owner.topologies))
            {
                return fail(error, "Could not gather GPU constraint links", Result::NotReady);
            }
            if (emitter.fieldReadback && !recordFieldReadback(device, impl_->fieldReducePipeline, emitter.capacity, emitter.fieldReadback))
            {
                return fail(error, "Could not reduce GPU particles for World Fields", Result::NotReady);
            }
            if (!emitter.particleGathers.empty() && !recordParticleFields(device, impl_->fieldGatherPipeline, emitter.capacity,
                    emitter.customFloatStride, emitter.renderRows.data() + 16, emitter.particleGathers))
            {
                return fail(error, "Could not gather GPU particles into Particle Fields", Result::NotReady);
            }
        }
        return present(device);
    }, error);
    if (dispatchResult != Result::Ok)
    {
        return dispatchResult;
    }
    for (auto& emitter : impl_->emitters)
        if (emitter.decal) placeGpuDecals(emitter, *root); // #175: the newest rows that arrived
    return Result::Ok;
}

auto PackageGpuRenderer::emitterCount() const noexcept -> std::size_t
{
    return impl_->emitters.size();
}

void PackageGpuRenderer::setRootSeed(std::uint32_t seed) noexcept
{
    for (auto& emitter : impl_->emitters)
        if (emitter.instanceId == 0) emitter.seed = seed;
}

void PackageGpuRenderer::setQualityTier(int tier) noexcept
{
    impl_->qualityTier = tier < 0 ? 0u : static_cast<std::uint32_t>(std::min(tier, 4)) + 1u;
}

} // namespace liberafx::godot_adapter
