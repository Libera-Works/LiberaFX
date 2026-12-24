// PackageGpuRenderer: attachment, events and the per-frame advance (creation: LiberaFxGodotGpuCreate.cpp).
#include "../Renderer/LiberaFxGodotSurface.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LiberaFxGodotGpuSpatial.h"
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
            else if (!emitter.proceduralModel.empty())
            {
                // #181: the scope's Procedural Model (its mesh set by bindProceduralMaterials), coloured by its
                // Procedural Material or white, times the Render Graph colour (INSTANCE_CUSTOM).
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
            material->set_shader_parameter("particle_custom_stride", static_cast<int>(emitter.customFloatStride));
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
                if (impl_->seeds) emitter.seed = impl_->seeds->systemSeed(emitter.nodeId.data(), emitter.seed);
                auto result = impl_->runOnRenderThread([&]() {
                    const auto setup = setupEmitter(*impl_->device, impl_->shader, impl_->publishShader,
                        impl_->publishPipeline, impl_->fieldSampler, impl_->emptyField, impl_->renderShader, impl_->standIns, emitter, error);
                    auto topologies = setup != Result::Ok ? setup : setupTopologies(*impl_->device, impl_->topologyPipelines,
                        emitter.particles, emitter.drawParticles(), emitter.capacity, emitter.topologyDraws, emitter.topologies, error);
                    if (topologies == Result::Ok && emitter.metaball)
                        topologies = setupMetaball(*impl_->device, impl_->metaballPipelines, emitter.drawParticles(), emitter.renderOutputs,
                            emitter.metaballMaxGridResolution, emitter.metaballSurface, error);
                    if (topologies == Result::Ok && emitter.constraints.enabled)
                        topologies = setupConstraints(*impl_->device, impl_->constraintPipelines, emitter.particles,
                            emitter.customStorage, emitter.events, emitter.eventCopies, emitter.capacity, emitter.constraints.shapes,
                            emitter.constraintSolver, error);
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
            if (mesh->get_surface_count() != 0 && resourceOwner.multiMesh.is_valid() && resourceOwner.multiMesh->get_mesh() != mesh)
            {
                resourceOwner.multiMesh->set_mesh(mesh);
                for (auto& variant : resourceOwner.viewVariants)
                    if (variant.multiMesh.is_valid()) variant.multiMesh->set_mesh(mesh);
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
                : emitter.model ? sprites::proceduralModelShader(blend, doubleSided, lodFade, !emitter.materialParameters.empty())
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
    // #147: this call's inputs are the fixed step's; the host records them from the advance after the first watch.
    const auto fixedInfo = host.fixedStepInfo();
    const auto fixed = fixedInfo.stepSeconds > 0;
    // #250: the particles before the advance's last step are the previous step the draws mix from, by renderBlend.
    const auto capturePrevious = fixed && host.renderInterpolation() && fixedStep >= 0 &&
        static_cast<std::uint32_t>(fixedStep) + 1 == fixedInfo.stepsLastAdvance;
    const auto renderBlend = host.renderBlend();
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
    // Each fluid after those that push it, whether they are flat or not.
    const auto lastStep = std::max(impl_->fluids ? impl_->fluids->lastStep() : 0u, impl_->volumes ? impl_->volumes->lastStep() : 0u);
    for (auto step = 0u; step <= lastStep; ++step)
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
    impl_->decideVisibility(root, host.displayHidden()); // #135: which emitters build render data this frame; #233 Hidden builds none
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
    // #250: the draws of the advance's last step are the ones shown; earlier steps' are overwritten, so they skip the mix.
    const auto drawnStep = fixedStep < 0 || static_cast<std::uint32_t>(fixedStep) + 1 == fixedInfo.stepsLastAdvance;
    const auto present = [this, drawnStep, renderBlend, elapsed](RenderingDevice& device, String& error) -> Result {
        for (auto& emitter : impl_->emitters)
        {
            // #250: what the draw-side kernels read: the last two steps mixed, or the last step.
            if (drawnStep && !recordRenderBlend(device, impl_->blendPipeline, emitter, renderBlend))
                return fail(error, "Could not mix the GPU particles between their last two steps", Result::NotReady);
            // #277: a fixed-step effect's ribbons are built for this frame from the particles it draws.
            if (drawnStep && emitter.renderBlend && !emitter.qualityStopped &&
                !recordTopologies(device, impl_->topologyPipelines, emitter.capacity, static_cast<float>(elapsed),
                    topologyRenderFrame(emitter), emitter.topologyDraws, emitter.particleResources().topologies, TopologyStage::Frame))
                return fail(error, "Could not build the GPU ribbons between two steps", Result::NotReady);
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
                frame.particleBase = emitter.particleResources().drawBase();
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
            if (!recordLiveOrder(device, impl_->livePipelines, emitter)) // #295
                return fail(error, "Could not count the live GPU instances", Result::NotReady);
            if (!recordModelInstances(device, impl_->modelShader, impl_->modelPipeline, emitter))
            {
                return fail(error, "Could not write the GPU model instances", Result::NotReady);
            }
            if (!recordSpriteInstances(device, impl_->spriteShader, impl_->spritePipeline, impl_->channelShader,
                    impl_->channelPipeline, emitter))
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
            return impl_->runOnRenderThread([&]() -> Result { return present(*impl_->device, error); }, error);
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
            emitter.qualityTier = impl_->qualityTier;
            emitter.finish = impl_->finish;
            if (!emitter.qualityStopped) emitter.stopCleared = false;
        }
        // #274 / #278: the pooled systems step together over their chunk's slots. Stopped systems never join. In the world
        // scope (the shared effect world's advance) they step across players (endGpuWorldBatch).
        const auto acrossPlayers = gpuWorldBatchOpen() && !fixed;
        if (acrossPlayers)
        {
            impl_->batchRounds.clear();
            auto* impl = impl_.get();
            const auto context = GpuWorldBatchContext{impl_->device, impl_->shader, impl_->fieldSampler, impl_->emptyField,
                impl_->pipeline, impl_->standIns, [impl](std::function<Result()> task) {
                    auto ignored = String{};
                    return impl->runOnRenderThread(std::move(task), ignored);
                }};
            addGpuWorldBatch(context, impl_->emitters, elapsed, delta, spawnPerSecond, impl_->batchedEmitters,
                [this, elapsed, present]() -> Result {
                    auto ignored = String{};
                    return finishAdvanceOnRenderThread(elapsed, present, ignored);
                });
        }
        else if (!prepareGpuBatches(device, impl_->shader, impl_->fieldSampler, impl_->emptyField, impl_->standIns, impl_->emitters,
                elapsed, delta, spawnPerSecond, impl_->batchRounds, impl_->batchedEmitters))
            return fail(error, "Could not prepare the GPU template pools", Result::NotReady);
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index)
        {
            auto& resourceOwner = impl_->emitters[index].particleResources();
            // #274: a system that steps in its template's pool reads its field rows from the pool's upload.
            if (!impl_->batchedEmitters[index])
            {
                if (device.buffer_update(resourceOwner.fieldMappingStorage, 0, kLbFieldMappingBytes, resourceOwner.fieldMappingData) != OK)
                {
                    return fail(error, "Could not upload generated field coordinates", Result::NotReady);
                }
                countGpuDispatch(0, 0, 1);
            }
            if (!uploadWorldFields(device, impl_->shader, impl_->fieldSampler, impl_->emptyField, impl_->standIns, resourceOwner))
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
            if (resourceOwner.eventCopies != 0 &&
                device.buffer_clear(resourceOwner.events, 0, emitter.capacity * resourceOwner.eventCopies * kLbParticleStride) != OK)
                return fail(error, "Could not clear GPU Event Points", Result::NotReady);
        }
        // #231 (quality-lod.md §8.1): a system's first stopped frame clears every particle and its spawn carry; the clock
        // is the host's (elapsed), so it resumes empty at the effect's age without a catch-up.
        for (auto& emitter : impl_->emitters)
        {
            if (!emitter.qualityStopped || emitter.stopCleared) continue;
            if (emitter.particleResources().pooled() ? !clearGpuPoolSlot(device, emitter) : // #278: its slot only
                    device.buffer_clear(emitter.particleResources().particles, 0, emitter.capacity * kLbParticleStride) != OK)
                return fail(error, "Could not clear a stopped GPU system", Result::NotReady);
            emitter.particleResources().previousValid = false; // #250: nothing left to mix with
            emitter.remainder = 0;
            emitter.cursor = 0;
            emitter.constraintSpawnTotal = 0;
            emitter.stopCleared = true;
        }
        if (capturePrevious)
            for (auto& emitter : impl_->emitters)
                if (!emitter.qualityStopped && !captureRenderPrevious(device, emitter))
                    return fail(error, "Could not copy the GPU particles before the last step", Result::NotReady);
        // #278: in the world scope a player whose systems all step in the pools records nothing here; an empty compute
        // list still cost a frame 0.05-0.1 ms (gpu-children, 1 effect x 4 children), so none is opened.
        auto ownSteps = !acrossPlayers;
        for (auto index = std::size_t{}; index < impl_->emitters.size() && !ownSteps; ++index)
            ownSteps = !impl_->emitters[index].qualityStopped && !impl_->batchedEmitters[index];
        if (!ownSteps) return Result::Ok; // the rest runs after the world's pools (endGpuWorldBatch)
        const auto list = device.compute_list_begin();
        if (list < 0) {
            return fail(error, "Godot could not begin LGPK compute", Result::NotReady);
        }
        countGpuDispatch(1, 0, 0);
        device.compute_list_bind_compute_pipeline(list, impl_->pipeline);
        recordGpuBatches(device, list, impl_->parameters, impl_->batchRounds);
        for (auto index = std::size_t{}; index < impl_->emitters.size(); ++index) {
            auto& emitter = impl_->emitters[index];
            auto& resourceOwner = emitter.particleResources();
            if (emitter.qualityStopped) continue; // #231: cleared above, not simulated
            if (impl_->batchedEmitters[index]) continue; // #274: stepped in its template's pool
            if (!recordParticleSimulation(device, list, emitter, resourceOwner, impl_->parameters, elapsed, delta, spawnPerSecond,
                    nullptr, nullptr, false, &impl_->constraintPipelines, impl_->pipeline, &impl_->eventSpawnPipeline))
            {
                device.compute_list_end();
                return fail(error, "Cannot mutate a sealed or retired GPU generation", Result::NotReady);
            }
        }
        device.compute_list_end();
        if (acrossPlayers) return Result::Ok; // the rest runs after the world's pools (endGpuWorldBatch)
        return finishAdvanceOnRenderThread(elapsed, present, error);
    }, error);
    if (dispatchResult != Result::Ok)
    {
        return dispatchResult;
    }
    for (auto& emitter : impl_->emitters)
        if (emitter.decal) placeGpuDecals(emitter, *root); // #175: the newest rows that arrived
    return Result::Ok;
}

auto PackageGpuRenderer::finishAdvanceOnRenderThread(double elapsed,
    const std::function<Result(RenderingDevice&, String&)>& present, String& error) -> Result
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
    return present(device, error);
}

auto PackageGpuRenderer::advanceFrame(SpawnableHost& host, double effectTime, double effectDelta, String& error,
    double spawnPerSecond) -> Result
{
    const auto fixed = host.fixedStepInfo();
    if (fixed.stepSeconds <= 0) return advance(host, effectTime, effectDelta, error, spawnPerSecond);
    // No step ran this frame: nothing simulates, the instances still follow the state (delta 0, the stale step delta of
    // timeSnapshot is not this frame's).
    if (fixed.stepsLastAdvance == 0) return advance(host, effectTime, 0, error, spawnPerSecond);
    // Every step has the same delta, so a step's dispatch does not depend on how steps fall into frames.
    for (auto step = 0u; step < fixed.stepsLastAdvance; ++step)
    {
        auto end = 0.0;
        auto result = host.fixedStepTime(step, end);
        if (result == Result::Ok)
            result = advance(host, end, fixed.stepSeconds, error, spawnPerSecond, static_cast<int>(step));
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
