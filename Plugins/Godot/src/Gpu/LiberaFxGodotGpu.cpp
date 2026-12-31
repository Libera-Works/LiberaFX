// PackageGpuRenderer: attachment, events and the per-frame advance (creation: LiberaFxGodotGpuCreate.cpp).
#include "../Renderer/LiberaFxGodotSurface.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotGpuWorldBatch.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include <algorithm>
#include <array>

namespace liberafx::godot_adapter {

PackageGpuRenderer::PackageGpuRenderer(std::shared_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

PackageGpuRenderer::~PackageGpuRenderer()
{
    impl_->stop();
}


auto PackageGpuRenderer::withoutRenderingDevice() -> bool
{
    if (withoutPicture()) return true;
    auto* server = godot::RenderingServer::get_singleton();
    return server && !server->get_rendering_device();
}

auto PackageGpuRenderer::leftOut() const noexcept -> bool { return impl_->leftOut; }

auto PackageGpuRenderer::unreadParameters() const -> const godot::PackedStringArray&
{
    return impl_->unreadParameters;
}

auto PackageGpuRenderer::lodModelsDrawingCapacity() const -> std::int64_t
{
    return std::count_if(impl_->emitters.begin(), impl_->emitters.end(),
        [](const auto& emitter) { return emitter.particleResources().live.lodsDrawCapacity; });
}

auto PackageGpuRenderer::nodePacks() const -> const std::vector<gpu_payload::NodePackUse>&
{
    return impl_->nodePacks;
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

auto PackageGpuRenderer::Impl::attachEmitter(godot::Node3D& root, Emitter& emitter, String& error) -> Result
{
        auto& resourceOwner = emitter.particleResources();
        if (emitter.nothing)
        {
            attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
            return Result::Ok;
        }
        if (emitter.decal)
        {
            // #175 a GPU Decal Renderer: no draw node; Decal nodes under root follow the read-back rows.
            attachGpuDecals(emitter);
            attachTopologies(root, true, emitter.topologyDraws, resourceOwner.topologies);
            return Result::Ok;
        }
        if (emitter.light)
        {
            attachGpuLights(emitter); // #150: no draw node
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
                material->set_shader(metaball_shaders::proceduralGpuShader(procedural_adapter::Blend::Alpha, true));
            }
            else if (emitter.spriteMaterial.kind == sprites::MaterialKind::Engine && emitter.spriteMaterial.engine.is_valid())
            {
                const auto engine = sprites::makeMaterial(emitter.spriteMaterial, emitter.sort.viewLayer);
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
            decideLive(emitter, resourceOwner.multiMesh->get_mesh(), resourceOwner.live);
            allocateInstances(resourceOwner.live, **resourceOwner.multiMesh);
            resourceOwner.multiMesh->set_visible_instance_count(emitter.capacity);
            resourceOwner.multiMesh->set_custom_aabb(gpuDrawBounds(unitsPerMetreOf(emitter)));
            auto* node = memnew(godot::MultiMeshInstance3D);
            node->set_as_top_level(true); // host world under the basis: never the owner's transform
            node->set_multimesh(resourceOwner.multiMesh);
            if (emitter.modelMaterial.is_valid())
            {
                // #380: the scope's Procedural Model with an Engine Material (Global Order: draw_order::prioritized).
                emitter.modelMaterial = prioritizedModelMaterial(emitter);
                node->set_material_override(emitter.modelMaterial);
                resourceOwner.parameters = attachParameters(emitter, material_parameters::reads(emitter.modelMaterial), node->get_instance());
            }
            else if (!emitter.ownMaterials())
            {
                // #181: the scope's Procedural Model (its mesh set by bindProceduralMaterials), coloured by its
                // Procedural Material or white, times the Render Graph colour (INSTANCE_CUSTOM); or every surface of an
                // Engine Model with its Procedural Material (#380).
                auto material = godot::Ref<godot::ShaderMaterial>{};
                material.instantiate();
                material->set_shader(sprites::proceduralModelShader(procedural_adapter::Blend::Alpha, true, false, !emitter.materialParameters.empty()));
                resourceOwner.material = material;
                node->set_material_override(material);
                resourceOwner.parameters = attachParameters(emitter, !emitter.materialParameters.empty(), node->get_instance()); // #337
            }
            else
                resourceOwner.parameters = attachParameters(emitter,
                    material_parameters::reads(resourceOwner.multiMesh->get_mesh()), node->get_instance()); // #300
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
        decideLive(emitter, {}, resourceOwner.live); // #295
        auto material = material_parameters::sharedSpriteMaterial(emitter.spriteMaterial, emitter.sort.priority); // #300
        resourceOwner.materialShared = material.is_valid();
        if (material.is_null()) material = godot::Ref<godot::ShaderMaterial>(makeSpriteMaterial(emitter));
        if (material.is_null())
        {
            return fail(error, "A GPU sprite material must be a ShaderMaterial using the Libera sprite include", Result::InvalidArgument);
        }
        resourceOwner.material = material;
        resourceOwner.live.readsState = readsParticleState(emitter, material);
        resourceOwner.outputTexture.instantiate();
        resourceOwner.outputTexture->set_texture_rd_rid(resourceOwner.output);
        if (!resourceOwner.materialShared)
        {
            material->set_shader_parameter("particle_state", resourceOwner.outputTexture);
            material->set_shader_parameter("particle_state_columns", static_cast<int>(emitter.presentationColumns));
            material->set_shader_parameter("particle_state_stride", static_cast<int>(emitter.presentationStride));
            material->set_shader_parameter("particle_named_first", static_cast<int>(liberafx::gpu::gpuParticleFixedRows(emitter.particleLayout) * 4u));
            material->set_shader_parameter("particle_named_words", static_cast<int>(liberafx::gpu::gpuParticleNamedRows(emitter.particleLayout) * 4u));
        }
        resourceOwner.spriteChannelTexture.instantiate();
        resourceOwner.spriteChannelTexture->set_texture_rd_rid(resourceOwner.spriteChannels);
        if (!resourceOwner.materialShared) material->set_shader_parameter("libera_sprite_data", resourceOwner.spriteChannelTexture);
        if (!resourceOwner.materialShared && resourceOwner.particleSort.slotImage.is_valid())
        {
            resourceOwner.particleSort.slotTexture.instantiate();
            resourceOwner.particleSort.slotTexture->set_texture_rd_rid(resourceOwner.particleSort.slotImage);
            material->set_shader_parameter("libera_slots", resourceOwner.particleSort.slotTexture);
            material->set_shader_parameter("libera_sorted", resourceOwner.particleSort.size != 0 || resourceOwner.live.enabled);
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
        allocateInstances(resourceOwner.live, **resourceOwner.multiMesh);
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
        resourceOwner.parameters = attachParameters(emitter, material_parameters::reads(godot::Ref<godot::Material>(material)), node->get_instance());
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
    settleGpuWorldBatch(impl_->waits); // the emitters move or go
    if (event.kind == SpawnableHostEventKind::Spawn) {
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
                if (source.borrows != 0) continue;
                if (source.capacity > kLbMaxParticles - capacity) {
                    return fail(error, "Active Godot GPU particle capacity exceeds 1000000",
                        Result::InsufficientWork);
                }
                capacity += source.capacity;
            }
            // Until the complete child scope is ready, local move-only owners
            // clean up partial setup (including earlier emitters) on any return.
            auto children = std::vector<Emitter>{};
            children.reserve(definition->emitters.size());
            impl_->emitters.reserve(impl_->emitters.size() + definition->emitters.size());
            for (auto index = std::size_t{}; index < definition->emitters.size(); ++index) {
                const auto& source = definition->emitters[index];
                children.push_back(impl_->makeEmitter(source));
                auto& emitter = children.back();
                emitter.containerId = containerId;
                emitter.instanceId = event.instanceId;
                emitter.startTime = event.time;
                emitter.seed = static_cast<std::uint32_t>(event.seed); // #213: the instance seed Core published
                if (impl_->seeds) emitter.seed = impl_->seeds->systemSeed(emitter.nodeId.data(), emitter.seed);
                auto result = impl_->runOnRenderThread([&]() {
                    const auto setup = setupEmitter(*impl_->device, impl_->publishShader, impl_->publishPipeline, emitter,
                        emitter.borrows == 0 ? nullptr : &emitter - emitter.borrows, error);
                    auto topologies = setup != Result::Ok ? setup : setupTopologies(*impl_->device, impl_->topologyPipelines,
                        emitter.particles, emitter.drawParticles(), emitter.particleLayout, emitter.capacity, emitter.topologyDraws, emitter.topologies, error);
                    if (topologies == Result::Ok && emitter.metaball)
                        topologies = setupMetaball(*impl_->device, impl_->metaballPipelines,
                            emitter.metaballMaxGridResolution, emitter.metaballSurface, error);
                    if (topologies == Result::Ok && !emitter.constraints.empty())
                        topologies = setupConstraints(*impl_->device, impl_->constraintPrograms, emitter.particles,
                            emitter.events, emitter.eventCopies, emitter.capacity, emitter.constraints,
                            emitter.constraintSolver, error);
                    if (topologies == Result::Ok)
                        topologies = setupFieldReadback(*impl_->device, impl_->fieldReducePrograms,
                            emitter.particles, emitter.fieldSource, emitter.fieldReadback, error);
                    if (topologies == Result::Ok)
                        topologies = setupParticleFields(*impl_->device, impl_->fieldGatherPrograms,
                            emitter.particles, emitter.particleFields, emitter.particleGathers, error);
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
        auto retired = std::remove_if(impl_->emitters.begin(), impl_->emitters.end(), [&](auto& emitter) {
            if (!all && !matches(emitter)) {
                return false;
            }
            if (emitter.borrows == 0) impl_->activeCapacity -= emitter.capacity;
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
        // #341: a GPU ribbon's Procedural Material runs in the strip's pixels; it decides the blending, sides and emission.
        auto& topologies = emitter.particleResources().topologies;
        for (auto index = std::size_t{}; index < emitter.topologyDraws.size() && index < topologies.size(); ++index)
        {
            const auto& draw = emitter.topologyDraws[index];
            auto& topology = topologies[index];
            if (!draw.valuesMaterial() || topology.material.is_null()) continue;
            const auto* container = emitter.instanceId == 0 ? nullptr : emitter.containerId.data();
            auto blend = procedural_adapter::Blend::Alpha;
            auto doubleSided = true;
            auto lodFade = false;
            auto bound = procedural.resolveMaterialFormat(container, emitter.instanceId, draw.materialChoice.procedural, blend, doubleSided, &lodFade);
            const auto shader = topologyProgramShader(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), doubleSided, lodFade, draw.valueRows != 0);
            const auto bind = [&](const godot::Ref<godot::ShaderMaterial>& material) {
                if (material->get_shader() != shader) material->set_shader(shader);
                return procedural.bindMaterial(container, emitter.instanceId, draw.materialChoice.procedural, material);
            };
            bound = bound && bind(topology.material);
            for (auto& variant : topology.viewVariants) bound = bound && (variant.material.is_null() || bind(variant.material)); // other cameras
            if (!bound)
            {
                godot::UtilityFunctions::push_error(godot::String("GPU ribbon's Procedural Material is unavailable in this scope: ") +
                    draw.materialChoice.procedural.c_str());
                return Result::InvalidBinary;
            }
        }
    }
    for (auto& emitter : impl_->emitters)
    {
        const ProceduralPackageRenderer::ModelAnimation* animation = nullptr;
        // #181: a GPU Model Renderer's Procedural Model: this scope's mesh.
        if (emitter.model && !emitter.proceduralModel.empty() && (emitter.material.is_valid() || emitter.modelMaterial.is_valid()))
        {
            auto& resourceOwner = emitter.particleResources();
            auto mesh = godot::Ref<godot::Mesh>{};
            if (!procedural.resolveModelMesh(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                    emitter.instanceId, emitter.proceduralModel, mesh) || mesh.is_null())
            {
                godot::UtilityFunctions::push_error(godot::String("GPU Procedural Model is unavailable in this scope: ") + emitter.proceduralModel.c_str());
                return Result::InvalidBinary;
            }
            // Set with its first surface only (its Point Set may have no points yet): Godot makes the indirect commands of a
            // MultiMesh when its mesh is set. The copies for other cameras get it too.
            const auto changed = mesh->get_surface_count() != 0 && resourceOwner.multiMesh.is_valid() && resourceOwner.multiMesh->get_mesh() != mesh;
            if (changed)
            {
                resourceOwner.multiMesh->set_mesh(mesh);
                for (auto& variant : resourceOwner.viewVariants)
                    if (variant.multiMesh.is_valid()) variant.multiMesh->set_mesh(mesh);
            }
            animation = procedural.modelAnimation(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralModel); // #351
            if (animation && changed)
            {
                emitter.movingBox = godot::AABB(animation->boxMin, animation->boxSize);
                if (emitter.material.is_null()) return Result::InvalidBinary; // an Engine Material: the tool refuses it
                animation->bind(emitter.material);
                if (emitter.proceduralMaterial.empty())
                    emitter.material->set_shader(sprites::proceduralModelShader(procedural_adapter::Blend::Alpha, true, false, true, true));
            }
            if (emitter.proceduralMaterial.empty()) continue;
        }
        if (emitter.proceduralMaterial.empty() || emitter.material.is_null())
        {
            continue;
        }
        emitter.scopeEpoch->invalidate();
        // A procedural sprite blends as its material says.
        auto blend = procedural_adapter::Blend::Alpha;
        auto doubleSided = true;
        auto lodFade = false;
        if (procedural.resolveMaterialFormat(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, blend, doubleSided, &lodFade))
        {
            blend = surface::inView(blend, emitter.sort.viewLayer, emitter.target.adds);
            const auto shader = emitter.metaball ? metaball_shaders::proceduralGpuShader(blend, doubleSided, lodFade)
                : emitter.model ? sprites::proceduralModelShader(blend, doubleSided, lodFade, !emitter.materialParameters.empty(), animation != nullptr)
                : makeSpriteProceduralShader(blend, lodFade);
            if (emitter.material->get_shader() != shader) emitter.material->set_shader(shader);
        }
        if (!procedural.bindMaterial(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, emitter.material))
        {
            godot::UtilityFunctions::push_error(godot::String("GPU Procedural Material is unavailable in this scope: ") + emitter.proceduralMaterial.c_str());
            return Result::InvalidBinary;
        }
        // The copies for other cameras (#249, #285) have materials of their own: the same program, time and textures.
        for (auto& variant : emitter.particleResources().viewVariants)
        {
            if (variant.material.is_null()) continue;
            if (variant.material->get_shader() != emitter.material->get_shader()) variant.material->set_shader(emitter.material->get_shader());
            if (!procedural.bindMaterial(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(), emitter.instanceId,
                    emitter.proceduralMaterial, variant.material))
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
    const auto fixedInfo = host.fixedStepInfo();
    const auto fixed = fixedInfo.stepSeconds > 0;
    // #250: the particles before the advance's last step are the previous step the draws mix from, by renderBlend.
    const auto capturePrevious = fixed && host.renderInterpolation() && fixedStep >= 0 &&
        static_cast<std::uint32_t>(fixedStep) + 1 == fixedInfo.stepsLastAdvance;
    const auto renderBlend = host.renderBlend();
    for (auto& emitter : impl_->emitters)
    {
        emitter.inputStep = fixedStep;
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
        if (fixedStep >= 0)
        {
            auto ran = GpuStep{};
            if (const auto read = host.gpuStep(scope, static_cast<std::uint32_t>(fixedStep), ran); read != Result::Ok)
                return fail(error, "Could not read a step of the advance", read);
            emitter.waits = !ran.runs;
            emitter.stepDelta = ran.delta;
            emitter.emissionOpen = ran.emissionOpen;
            emitter.emissionSeconds = ran.emissionSeconds;
            if (!emitter.emissionOpen && !emitter.waits) emitter.births.clearBurst();
            continue;
        }
        emitter.waits = false;
        emitter.stepDelta = delta;
        auto window = host::EmissionWindow{};
        const auto endResult = host::scopeEmissionWindow(host, scope, elapsed - delta, emitter.startTime, elapsed, window);
        if (endResult != Result::Ok)
            return fail(error, "Could not read GPU scope emission end", endResult);
        emitter.emissionOpen = window.open;
        emitter.emissionSeconds = window.seconds;
        if (!emitter.emissionOpen) emitter.births.clearBurst();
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
    // Each fluid after those that push it, whether they are flat or not.
    auto stepFluids = true;
    if (fixedStep >= 0)
    {
        auto ran = GpuStep{};
        if (const auto read = host.gpuStep({}, static_cast<std::uint32_t>(fixedStep), ran); read != Result::Ok)
            return fail(error, "Could not read a step of the advance", read);
        stepFluids = ran.fluids;
    }
    const auto lastStep = std::max(impl_->fluids ? impl_->fluids->lastStep() : 0u, impl_->volumes ? impl_->volumes->lastStep() : 0u);
    for (auto step = 0u; stepFluids && step <= lastStep; ++step)
    {
        auto result = impl_->fluids ? impl_->fluids->advance(host, elapsed, delta, step, error) : Result::Ok;
        if (result == Result::Ok && impl_->volumes) result = impl_->volumes->advance(host, elapsed, delta, step, error);
        if (result != Result::Ok) return result;
    }
    if (impl_->emitters.empty()) {
        return impl_->handOffFieldSources(host, error); // fluids alone can be World Field sources
    }
    auto* root = Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->rootId));
    const auto quality = host.hostQuality();
    placeSortedDraws(impl_->emitters, root, host, // sort-order.md, bounds.md: before any geometry
        lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    // #250: the draws of the advance's last step are the ones shown; nothing is made for those of an earlier step.
    const auto drawnStep = fixedStep < 0 || static_cast<std::uint32_t>(fixedStep) + 1 == fixedInfo.stepsLastAdvance;
    if (drawnStep) impl_->decideVisibility(root, host.displayHidden()); // #135: which emitters build render data this frame; #233 Hidden builds none
    for (auto& emitter : impl_->emitters)
    {
        auto consumer = Transform3D{};
        const auto presented = publishParticles(emitter, host, error, &consumer);
        if (presented != Result::Ok) return presented;
        const auto mapped = updateFieldMappings(emitter, root, consumer, error);
        if (mapped != Result::Ok) return mapped;
        const auto viewed = updateRenderView(emitter, host, root, elapsed, error);
        if (viewed != Result::Ok) return viewed;
        // W6-1/W8: the World Fields this scope reads, as of this step.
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
        const auto fields = emitter.borrows != 0 ? Result::Ok : host.worldFieldGpuData(scope, fixedStep, words, wordCount);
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
            // #455: behind the words, the fluid grids that are copied on the GPU.
            const auto block = liberafx::world_field_pack::blockWords(words, wordCount);
            if (block > (1u << 26)) return fail(error, "The World Fields of GPU particles are too large", Result::InsufficientWork);
            resourceOwner.worldFieldWords = static_cast<std::uint32_t>(block);
            resourceOwner.worldFieldUpload = static_cast<std::uint32_t>(wordCount);
            resourceOwner.worldFieldFrame = fluidGridFrame();
        }
    }
    if (impl_->drawBoxes) placeDrawBoxes(impl_->emitters, root, host); // #413
    const auto fieldSources = impl_->handOffFieldSources(host, error);
    if (fieldSources != Result::Ok) return fieldSources;
    // Presentation: the Render Graph, then the model / sprite instance kernels that write the MultiMesh
    // buffers (sprite-materials.md), then the published particle texture.
    // Of the systems that are put off, or of the others.
    const auto present = [this, drawnStep, renderBlend, elapsed](RenderingDevice& device, bool putOff, String& error) -> Result {
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index)
        {
            if (impl_->putOff[index] != putOff) continue;
            auto& emitter = impl_->emitters[index];
            // #250: what the draw-side kernels read: the last two steps mixed, or the last step.
            if (drawnStep && emitter.borrows == 0 && !recordRenderBlend(device, impl_->blendPrograms, emitter, renderBlend))
                return fail(error, "Could not mix the GPU particles between their last two steps", Result::NotReady);
            // #277: a fixed-step effect's ribbons are built for this frame from the particles it draws.
            if (drawnStep && emitter.renderBlend && !emitter.qualityStopped &&
                !recordTopologies(device, impl_->topologyPipelines, emitter.capacity, static_cast<float>(elapsed),
                    topologyRenderFrame(emitter), emitter.topologyDraws, emitter.particleResources().topologies, TopologyStage::Frame))
                return fail(error, "Could not build the GPU ribbons between two steps", Result::NotReady);
            if (!recordEventSpawnReadback(device, emitter, emitter.particleResources(), impl_->eventSpawnDrops)) // #399
                return fail(error, "Could not read back the GPU spawn state", Result::NotReady);
            if (!drawnStep) continue;
            if (impl_->drawBoxes && drawnStep && !recordStripBoxes(device, *impl_->drawBoxes, emitter, error)) // #413
                return fail(error, "Could not measure the GPU ribbons", Result::NotReady);
            // #135: not in view: the simulation ran; skip the Render Graph and instance writes (the last instances
            // stay), but keep publishing the particle state for a material that reads it.
            if (!emitter.buildRender)
            {
                if (emitter.live.readsState && !publishParticleTexture(device, impl_->publishPipeline, emitter))
                    return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
                continue;
            }
            if (!recordRenderGraph(device, impl_->graphPrograms, emitter))
            {
                return fail(error, "Could not evaluate the GPU Render Graph", Result::NotReady);
            }
            if (emitter.decal && !recordRowsReadback(device, emitter, emitter.particleResources().decals)) // #175
                return fail(error, "Could not read back the GPU decal rows", Result::NotReady);
            if (!recordGpuLights(device, emitter)) // #150
                return fail(error, "Could not read back the GPU light rows", Result::NotReady);
            // #181: GPU ribbons with an Engine Material expand their built strips for this frame's camera.
            if (!recordTopologySurfaces(device, impl_->topologyPipelines, emitter.topologyDraws, emitter.particleResources().topologies))
            {
                return fail(error, "Could not expand the GPU ribbon surfaces", Result::NotReady);
            }
            if (emitter.metaball)
            {
                if (!recordMetaball(device, impl_->metaballPipelines, emitter, emitter.particleResources().metaballSurface))
                {
                    return fail(error, "Could not build the GPU metaball surface", Result::NotReady);
                }
            }
            if (!recordParticleSort(device, impl_->sortPrograms, emitter))
            {
                return fail(error, "Could not sort the GPU particles", Result::NotReady);
            }
            if (!recordLiveOrder(device, impl_->livePrograms, emitter)) // #295
                return fail(error, "Could not count the live GPU instances", Result::NotReady);
            if (!recordModelInstances(device, impl_->modelPrograms, emitter))
            {
                return fail(error, "Could not write the GPU model instances", Result::NotReady);
            }
            if (!recordSpriteInstances(device, impl_->spritePrograms, impl_->channelShader, impl_->channelPipeline, emitter))
            {
                return fail(error, "Could not write the GPU sprite instances", Result::NotReady);
            }
            if (impl_->drawBoxes && drawnStep && !recordDrawBox(device, *impl_->drawBoxes, emitter, error)) // #413
                return fail(error, "Could not measure the GPU instances", Result::NotReady);
            // #285 the further cameras of a draw that reads the camera, or whose material sees other LOD Fades.
            if (!impl_->recordViewVariants(device, emitter))
                return fail(error, "Could not write the GPU instances of a further camera", Result::NotReady);
            if (emitter.live.readsState && !publishParticleTexture(device, impl_->publishPipeline, emitter))
            {
                return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
            }
        }
        return Result::Ok;
    };
    if (delta == 0)
    {
        // In a pause nothing steps, and a burst waits until time moves, as with CPU particles. Only a system that has not stepped
        // yet does, so the burst at the start is born at time 0 (#224). readBurstInputs only reads the trigger counters, and the
        // full inputs below read the same counters again without counting a trigger twice.
        auto first = false;
        for (auto& emitter : impl_->emitters) {
            readBurstInputs(emitter, host);
            if (emitter.qualityStopped) emitter.births.clearBurst(); // #231: dropped
            first = first || (!emitter.qualityStopped && emitter.borrows == 0 && !emitter.waits && emitter.births.runs(0));
        }
        if (!first && !stopping)
        {
            // No simulation, but the instances still follow the current state and Draw Matrix: quads are
            // written by kernels, not read from the particle state by the material as billboards were.
            impl_->putOff.assign(impl_->emitters.size(), false);
            return impl_->runOnRenderThread([&]() -> Result { return present(*impl_->device, false, error); }, error);
        }
    }
    for (auto& emitter : impl_->emitters) {
        if (emitter.borrows != 0) continue; // #562: what follows is the simulation
        const auto inputs = readFrameInputs(emitter, host, error); // burst, Emitter Matrix, Owner Discontinuity
        if (inputs != Result::Ok) return inputs;
        if (emitter.qualityStopped) emitter.births.clearBurst(); // #231: a stopped system's bursts are dropped
        // #128: the Owner Discontinuity rows travel in FieldMappings (rows 16-21), uploaded with the field rows below.
        if (!writeEffectValues(emitter))
            return fail(error, "GPU Owner Discontinuity rows are not allocated", Result::NotReady);
    }
    const auto dispatchResult = impl_->runOnRenderThread([&]() -> Result {
        auto& device = *impl_->device;
        for (auto& emitter : impl_->emitters)
        {
            emitter.qualityTier = impl_->qualityTier;
            emitter.finish = impl_->finish;
            if (!emitter.qualityStopped) emitter.stopCleared = false;
        }
        // #278: the pooled systems step together over their chunk's slots, in the shared effect world's advance across players. Their
        // steps are put off (LiberaFxGodotGpuWorldBatch.h); the others are needed at once. Stopped systems do not step.
        impl_->putOff.resize(impl_->emitters.size());
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index) 
        {
            const auto borrows = impl_->emitters[index].borrows; // #562: drawn when its particles have stepped
            impl_->putOff[index] = borrows != 0 ? impl_->putOff[index - borrows] : canPutOffGpuStep(impl_->emitters[index]);
        }
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index)
        {
            if (impl_->emitters[index].borrows != 0) continue;
            auto& resourceOwner = impl_->emitters[index].particleResources();
            // #274: a step that is put off has a copy of its field rows.
            if (!impl_->putOff[index])
            {
                if (device.buffer_update(resourceOwner.fieldMappingStorage, 0, kLbFieldMappingBytes, resourceOwner.fieldMappingData) != OK)
                {
                    return fail(error, "Could not upload generated field coordinates", Result::NotReady);
                }
                countGpuDispatch(0, 0, 1);
            }
            if (!uploadWorldFields(device, resourceOwner))
            {
                return fail(error, "Could not upload World Fields", Result::NotReady);
            }
            if (resourceOwner.worldFieldWords != 0) countGpuDispatch(0, 0, 1);
        }
        // #140: Point Set snapshots of the previous frame, installed into the readers' uploaded World Field data.
        // #399: and the points that the waters threw, which stepped before the particles in this frame.
        const auto waters = impl_->volumes ? impl_->volumes->pointSets() : std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>{};
        auto waterSets = std::vector<GpuFluidPointSet*>{};
        for (const auto& water : waters) waterSets.push_back(&water->source);
        if (!recordPointSetPublishes(device, impl_->pointSetPipelines, impl_->emitters, waterSets))
            return fail(error, "Could not publish GPU Point Sets", Result::NotReady);
        // #175: the snapshots read the Event Points the last frame recorded; this frame's steps start from none.
        for (auto& emitter : impl_->emitters)
        {
            auto& resourceOwner = emitter.particleResources();
            // #212: this frame's first step takes the installed Event Points. #290: none after Finish at the root; a
            // Spawnable instance is not ended by it.
            emitter.eventSpawnTake = !(impl_->finishRequested && emitter.instanceId == 0);
            if (emitter.waits || (!emitter.qualityStopped && !emitter.births.runs(emitter.stepDelta))) continue; // its events wait for its next step
            if (resourceOwner.eventCopies != 0 &&
                device.buffer_clear(resourceOwner.events, 0, emitter.capacity * resourceOwner.eventCopies * liberafx::gpu::kLbGpuFullParticleBytes) != OK)
                return fail(error, "Could not clear GPU Event Points", Result::NotReady);
        }
        // #231 (quality-lod.md §8.1): a system's first stopped frame clears every particle and its spawn carry; the clock
        // is the host's (elapsed), so it resumes empty at the effect's age without a catch-up.
        for (auto& emitter : impl_->emitters)
        {
            if (!emitter.qualityStopped || emitter.stopCleared || emitter.borrows != 0) continue;
            if (emitter.particleResources().pooled() ? !clearGpuPoolSlot(device, emitter) : // #278: its slot only
                    device.buffer_clear(emitter.particleResources().particles, 0, emitter.capacity * emitter.particleStride()) != OK)
                return fail(error, "Could not clear a stopped GPU system", Result::NotReady);
            emitter.particleResources().previousValid = false; // #250: nothing left to mix with
            if (emitter.fieldReadback) forgetFieldReadback(*emitter.fieldReadback); // its points
            for (const auto& gather : emitter.particleGathers) gather->forget(); // its grids
            emitter.births.stop();
            emitter.stopCleared = true;
        }
        if (capturePrevious)
            for (auto& emitter : impl_->emitters)
                if (!emitter.qualityStopped && !emitter.waits && !canPutOffGpuStep(emitter) && !captureRenderPrevious(device, emitter))
                    return fail(error, "Could not copy the GPU particles before the last step", Result::NotReady);
        auto waiting = false, atOnce = false;
        const auto context = impl_->stepContext();
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index)
        {
            auto& emitter = impl_->emitters[index];
            if (emitter.borrows != 0 || emitter.waits) continue;
            if (!impl_->putOff[index])
            {
                atOnce = atOnce || !emitter.qualityStopped;
                continue;
            }
            waiting = true;
            if (capturePrevious) addGpuWorldCopy(emitter);
            auto step = GpuParticleStep{};
            if (prepareParticleStep(emitter, elapsed, emitter.stepDelta, spawnPerSecond, step)) addGpuWorldStep(emitter, stepInput(emitter, step));
        }
        // An empty compute list still cost a frame 0.05-0.1 ms (gpu-children, 1 effect x 4 children), so none is opened.
        if (atOnce)
        {
            auto list = device.compute_list_begin(); // a system with Constraints ends it and begins another (recordConstraintLinks)
            if (list < 0) return fail(error, "Godot could not begin LGPK compute", Result::NotReady);
            countGpuDispatch(1, 0, 0);
            for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index)
            {
                auto& emitter = impl_->emitters[index];
                if (emitter.qualityStopped || emitter.borrows != 0 || emitter.waits || impl_->putOff[index]) continue; // #231: cleared above, not simulated
                if (!recordParticleSimulation(device, list, context, emitter, elapsed, emitter.stepDelta, spawnPerSecond, &impl_->constraintPrograms,
                        &impl_->topologyPipelines))
                {
                    if (list >= 0) device.compute_list_end();
                    return fail(error, "Cannot record the GPU simulation", Result::NotReady);
                }
            }
            device.compute_list_end();
        }
        if (waiting)
        {
            auto* impl = impl_.get();
            auto rest = std::function<Result()>{};
            if (drawnStep) // the draws of an earlier fixed step are not shown
                rest = [impl, present]() -> Result {
                    auto ignored = String{};
                    return present(*impl->device, true, ignored);
                };
            impl_->waits = addGpuWorldRest({impl_->device, context, [impl](std::function<Result()> task) {
                    auto ignored = String{};
                    return impl->runOnRenderThread(std::move(task), ignored);
                }}, std::move(rest));
            if (!gpuWorldBatchOpen())
                if (const auto ran = runGpuWorldBatch(); ran != Result::Ok) return fail(error, "Could not step the GPU particles of the pools", ran);
        }
        const auto finished = finishAdvanceOnRenderThread(elapsed, error);
        return finished == Result::Ok ? present(device, false, error) : finished;
    }, error);
    if (dispatchResult != Result::Ok)
    {
        return dispatchResult;
    }
    for (auto& emitter : impl_->emitters)
        if (emitter.decal) placeGpuDecals(emitter, *root); // #175: the newest rows that arrived
    showLights(true);
    return Result::Ok;
}

void PackageGpuRenderer::showLights(bool visible)
{
    auto* root = impl_ ? Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->lightRoot)) : nullptr;
    if (!root) return;
    for (auto& emitter : impl_->emitters)
        if (placeGpuLights(emitter, *root, visible) != Result::Ok) UtilityFunctions::push_error("LIBERA FX: Godot could not make an engine light.");
}

auto PackageGpuRenderer::finishAdvanceOnRenderThread(double elapsed, String& error) -> Result
{
    auto& device = *impl_->device;
    for (auto& emitter : impl_->emitters)
    {
        if (emitter.qualityStopped) continue; // #231
        if (!recordTopologies(device, impl_->topologyPipelines, emitter.capacity, static_cast<float>(elapsed),
                topologyRenderFrame(emitter), emitter.topologyDraws, emitter.particleResources().topologies,
                emitter.renderBlend ? TopologyStage::Step : TopologyStage::All)) // #277
        {
            return fail(error, "Could not build GPU topologies", Result::NotReady);
        }
        if (emitter.fieldReadback && !recordFieldReadback(device, impl_->fieldReducePrograms, emitter.capacity, emitter.fieldReadback))
        {
            return fail(error, "Could not reduce GPU particles for World Fields", Result::NotReady);
        }
        if (!emitter.particleGathers.empty() && !recordParticleFields(device, impl_->fieldGatherPrograms, emitter.capacity,
                emitter.particleLayout, emitter.renderRows.data() + 16, emitter.particleGathers))
        {
            return fail(error, "Could not gather GPU particles into Particle Fields", Result::NotReady);
        }
    }
    return Result::Ok;
}

auto PackageGpuRenderer::advanceFrame(SpawnableHost& host, double effectTime, double effectDelta, String& error,
    double spawnPerSecond) -> Result
{
    const auto fixed = host.fixedStepInfo();
    // Without a step in this frame nothing of a fixed step simulates; the instances still follow the state (delta 0, the
    // stale step delta of timeSnapshot is not this frame's).
    if (fixed.stepsLastAdvance == 0) return advance(host, effectTime, fixed.stepSeconds > 0 ? 0 : effectDelta, error, spawnPerSecond);
    for (auto step = 0u; step < fixed.stepsLastAdvance; ++step)
    {
        auto ran = GpuStep{};
        auto result = host.gpuStep({}, step, ran);
        if (result == Result::Ok) result = advance(host, ran.time, ran.delta, error, spawnPerSecond, static_cast<int>(step));
        if (result != Result::Ok) return result;
    }
    return Result::Ok;
}

auto PackageGpuRenderer::emitterCount() const noexcept -> std::size_t
{
    return impl_->emitters.size();
}

void PackageGpuRenderer::useSeeds(const SpawnableHost& host) noexcept
{
    impl_->seeds = &host;
    for (auto& emitter : impl_->emitters)
        if (emitter.instanceId == 0) emitter.seed = host.systemSeed(emitter.nodeId.data(), host.instanceSeed());
}

void PackageGpuRenderer::setQualityTier(int tier) noexcept
{
    impl_->qualityTier = tier < 0 ? 0u : static_cast<std::uint32_t>(std::min(tier, 4)) + 1u;
}

void PackageGpuRenderer::setFinish(const EffectFinishState& finish) noexcept
{
    impl_->finish = {finish.shaderTime(), finish.shaderProgress()};
    impl_->finishRequested = finish.requested;
}

} // namespace liberafx::godot_adapter
