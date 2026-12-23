// PackageGpuRenderer::create: builds the GPU renderer (programs, emitters, resources) from a package.
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuSpatial.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "LiberaFxGodotCameraProjection.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include <array>

namespace liberafx::godot_adapter {

auto PackageGpuRenderer::create(const SpawnablePackage& package, const Textures& textureBindings,
    std::unique_ptr<PackageGpuRenderer>& out, godot::String& error, const ModelResolver& resolveModel,
    const SpriteMaterialResolver& resolveSpriteMaterial) -> Result
{
    auto unreadParameters = godot::PackedStringArray{}; // #300
    // Each GPU Model Renderer's model, with its material overrides, from the player's bindings.
    const auto resolveModels = [&](std::vector<EmitterConfig>& configs) -> Result
    {
        if (withoutPicture()) return Result::Ok; // #390: nothing is looked up to be drawn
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
                material_parameters::noteUnread(config.materialParameters, material_parameters::reads(config.spriteMaterial.engine),
                    config.spriteSource.material, config.spriteSource.materials, unreadParameters);
                continue;
            }
            // #181: a Procedural Model's mesh exists once its scope does (bindProceduralMaterials).
            if (!config.proceduralModel.empty() && !config.modelSource.materials.empty())
            {
                if (!resolveModel || resolveModel(config.modelSource, config.modelMesh, config.modelMaterial, config.modelInputs) != Result::Ok ||
                    config.modelMaterial.is_null())
                    return fail(error, "The GPU model renderer's material or its textures are unbound", Result::InvalidArgument);
                material_parameters::noteUnread(config.materialParameters, material_parameters::reads(config.modelMaterial),
                    "builtin:procedural-model", config.modelSource.materials, unreadParameters);
                continue;
            }
            if (!config.proceduralModel.empty())
            {
                material_parameters::noteUnread(material_parameters::withoutOwn(config.materialParameters), false, "builtin:procedural-model", {}, unreadParameters);
                continue;
            }
            if (!resolveModel || resolveModel(config.modelSource, config.modelMesh, config.modelMaterial, config.modelInputs) != Result::Ok || config.modelMesh.is_null())
                return fail(error, "The GPU model renderer's model or materials are unbound", Result::InvalidArgument);
            material_parameters::noteUnread(config.materialParameters, material_parameters::reads(config.modelMesh),
                config.modelSource.assetPath, config.modelSource.materials, unreadParameters);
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
    const auto addPacks = [&](const std::vector<gpu_payload::NodePackUse>& packs) {
        for (const auto& pack : packs)
            if (std::none_of(impl->nodePacks.begin(), impl->nodePacks.end(), [&](const auto& item) { return item.id == pack.id; }))
                impl->nodePacks.push_back(pack);
    };
    addPacks(root.nodePacks);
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
    if (package.autoDestroyWhenIdle && !package.dynamicEmissionKeepAlive && !package.rootGpuLifetimeKnown && // #290
        (!impl->emitters.empty() || !rootFluids.empty() || !rootVolumes.empty())) {
        return fail(error, "GPU particles or a fluid at the effect root have no known longest lifetime, so the effect cannot end automatically when idle: give them one, or turn that setting off and call finish or stop",
            Result::UnsupportedBinary);
    }
    for (const auto& entry : package.templates) {
        auto definition = EmitterTemplate{};
        definition.containerId = entry.containerId;
        auto scope = GpuScopeConfig{};
        result = readGpuScope(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, textureBindings, scope, error);
        addPacks(scope.nodePacks);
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
    if (withoutRenderingDevice() && (!impl->emitters.empty() || !rootFluids.empty() || !rootVolumes.empty() || !impl->templates.empty()))
    {
        // Nothing of the GPU half exists, and the CPU parts of the effect play on. What
        // stays are the textures that draws would have taken from a fluid, so that those draws are left out too.
        impl->emitters.clear();
        impl->templates.erase(std::remove_if(impl->templates.begin(), impl->templates.end(),
            [](const auto& definition) { return definition.drawBindings.empty(); }), impl->templates.end());
        for (auto& definition : impl->templates)
        {
            definition.emitters.clear();
            definition.fluids.clear();
            definition.volumes.clear();
        }
        impl->leftOut = true;
        out.reset(new PackageGpuRenderer(std::move(impl)));
        return Result::Ok;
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

    impl->unreadParameters = unreadParameters;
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
            if (const auto made = impl->createPrograms(package.fixedStepRate != 0, error); made != Result::Ok) return made;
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
            impl->eventSpawnPipeline.fieldSampler = impl->fieldSampler; // #212
            impl->eventSpawnPipeline.emptyField = impl->emptyField;
            impl->eventSpawnPipeline.standIns = &impl->standIns;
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
                    result = setupTopologies(*impl->device, impl->topologyPipelines, emitter.particles, emitter.drawParticles(), emitter.capacity,
                        emitter.topologyDraws, emitter.topologies, error);
                }
                if (result == Result::Ok && emitter.metaball) {
                    result = setupMetaball(*impl->device, impl->metaballPipelines, emitter.drawParticles(), emitter.renderOutputs,
                        emitter.metaballMaxGridResolution, emitter.metaballSurface, error);
                }
                if (result == Result::Ok && emitter.constraints.enabled) {
                    result = setupConstraints(*impl->device, impl->constraintPipelines, emitter.particles, emitter.customStorage,
                        emitter.events, emitter.eventCopies, emitter.capacity, emitter.constraints.shapes, emitter.constraintSolver, error);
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
