// PackageRenderRenderer: creation, attachment, per-frame values, statistics and lifecycle events.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRender.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Host/LbSceneBindings.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_set>

namespace liberafx::godot_adapter {


using render_detail::sameId;
using render_detail::toReal;
PackageRenderRenderer::PackageRenderRenderer(const MeshBindings& meshBindings,
    const TextureBindings& textureBindings)
    : procedural_(std::make_unique<ProceduralPackageRenderer>()), meshBindings_(meshBindings), textureBindings_(textureBindings)
{
}

auto PackageRenderRenderer::showsFluid(const Draw& draw) -> bool { return !draw.generatedTextures.empty(); }

auto PackageRenderRenderer::showsFluid(const CpuParticleDraw& draw) -> bool
{
    return !draw.generatedTextures.empty() || !draw.modelDraw.generatedTextures.empty();
}

auto PackageRenderRenderer::create(const host::EffectPlan& plan,
    const MeshBindings& meshBindings, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings,
    std::unique_ptr<PackageRenderRenderer>& out, godot::String& error, PackageGpuRenderer* gpu, std::shared_ptr<const Draws>* kept) -> Result
{
    if (out) {
        return Result::Busy;
    }
    const auto& package = plan.package();
    // Without a RenderingDevice no fluid runs, so what shows a fluid's texture is not drawn.
    // A Procedural Material that reads only the flow (#488) stays: without a fluid nothing moves it.
    auto candidate = std::unique_ptr<PackageRenderRenderer>(
        new PackageRenderRenderer(meshBindings, textureBindings));
    candidate->gpu_ = gpu;
    const auto leaveOut = [gpu, procedural = candidate->procedural_.get()](auto& draws, const std::array<std::uint8_t, 16>& container) {
        if (!gpu || !gpu->leftOut()) return;
        draws.erase(std::remove_if(draws.begin(), draws.end(), [&](const auto& item) {
            return showsFluid(item) || (!item.proceduralMaterial.empty() && procedural->showsDye(container, item.proceduralMaterial));
        }), draws.end());
    };
    if (gpu)
        candidate->procedural_->setFluidPictures([gpu](const draw::Id& producer, const draw::Id& container, std::uint64_t instance, draw::TextureOutput output) {
            return gpu->outputTexture(producer, container, instance,
                output == draw::TextureOutput::FluidDye ? gpu_payload::GeneratedOutput::Dye : gpu_payload::GeneratedOutput::Field);
        });
    if (withoutPicture()) // #390: the scopes come and go with the effect's events, each without a draw
    {
        candidate->procedural_->prepareNothing(package);
        auto nothing = std::make_shared<Draws>();
        for (const auto& item : package.templates) nothing->templates.emplace_back().containerId = item.containerId;
        candidate->draws_ = std::move(nothing);
        out = std::move(candidate);
        return Result::Ok;
    }
    const auto proceduralResult = candidate->procedural_->prepare(plan, textureBindings);
    if (proceduralResult != Result::Ok)
    {
        return proceduralResult;
    }
    if (kept && *kept)
    {
        candidate->draws_ = *kept;
        out = std::move(candidate);
        return Result::Ok;
    }
    const auto draws = std::make_shared<Draws>();
    const auto level = featureLevel(package); // #391
    auto result = readDraws(plan, 0, level, meshBindings,
        textureBindings, materialBindings, draws->root,
        draws->rootCpuParticles, gpu ? &gpu->drawBindings({}) : nullptr, draws->rootRenderView, draws->unmerged, error); // #128
    if (result != Result::Ok) {
        return result;
    }
    leaveOut(draws->root, {});
    leaveOut(draws->rootCpuParticles, {});
    draws->templates.reserve(package.templates.size());
    auto scope = std::size_t{};
    for (const auto& item : package.templates) {
        auto definition = TemplateDraws{};
        definition.containerId = item.containerId;
        auto view = godot::String{};
        result = readDraws(plan, ++scope, level, meshBindings, textureBindings,
            materialBindings, definition.draws, definition.cpuParticles,
            gpu ? &gpu->drawBindings(item.containerId) : nullptr, view, draws->unmerged, error);
        if (result != Result::Ok) {
            return result;
        }
        leaveOut(definition.draws, item.containerId);
        leaveOut(definition.cpuParticles, item.containerId);
        draws->templates.push_back(std::move(definition));
    }
    candidate->draws_ = draws;
    if (kept) *kept = draws;
    out = std::move(candidate);
    return Result::Ok;
}

PackageRenderRenderer::~PackageRenderRenderer()
{
    clear();
}

// #302: the draws that nobody draws, and into each one of every renderer's name.
auto PackageRenderRenderer::missingDraws(const std::vector<CpuParticleDraw>& draws, std::vector<const draw::ProjectRenderer*>* each) -> std::uint32_t
{
    auto count = std::uint32_t{};
    for (const auto& draw : draws)
    {
        if (!draw.project || project_renderers::find(*draw.project->project)) continue;
        ++count;
        const auto& renderer = *draw.project->project;
        if (each && std::none_of(each->begin(), each->end(), [&](const auto* known) { return known->name == renderer.name; })) each->push_back(&renderer);
    }
    return count;
}

auto PackageRenderRenderer::missingRenderers() const -> godot::PackedStringArray
{
    auto each = std::vector<const draw::ProjectRenderer*>{};
    static_cast<void>(missingDraws(draws_->rootCpuParticles, &each));
    for (const auto& item : draws_->templates) static_cast<void>(missingDraws(item.cpuParticles, &each));
    auto names = godot::PackedStringArray{};
    for (const auto* renderer : each) names.append(godot::String::utf8(renderer->name.c_str()));
    return names;
}

void PackageRenderRenderer::reportMissingRenderers(SpawnableHost& host, const godot::String& effect) const
{
    auto each = std::vector<const draw::ProjectRenderer*>{};
    if (const auto root = missingDraws(draws_->rootCpuParticles, &each); root != 0) static_cast<void>(host.addEngineCount(StatisticsCounter::RendererMissing, root));
    for (const auto& item : draws_->templates) static_cast<void>(missingDraws(item.cpuParticles, &each));
    // Main thread, one run of the game. No Godot type: a static one would be freed after the engine has gone.
    static auto warned = std::unordered_set<std::string>{};
    for (const auto* renderer : each)
        if (warned.insert(renderer->name).second)
            godot::UtilityFunctions::push_warning("LIBERA FX: Effect '", effect, "': ", project_renderers::missing(*renderer));
}

void PackageRenderRenderer::reportPlainSlots(SpawnableHost& host) const
{
    const auto report = [&](const std::vector<CpuParticleDraw>& draws)
    {
        for (const auto& draw : draws)
        {
            const auto mesh = draw.model && !draw.proceduralOnEngineModel() ? meshBindings_.find(draw.modelDraw.assetIdentity) : meshBindings_.end();
            if (mesh == meshBindings_.end()) continue;
            for (auto slot = 0; slot < mesh->second->get_surface_count(); ++slot)
                if (draw.modelDraw.materials.count(slot) == 0 && mesh->second->surface_get_material(slot).is_null())
                    host.modelWithoutMaterial(mesh->first, static_cast<std::uint32_t>(slot));
        }
    };
    report(draws_->rootCpuParticles);
    for (const auto& item : draws_->templates) report(item.cpuParticles);
}

auto PackageRenderRenderer::attach(godot::Node& owner, const CoordinateBasis& coordinates, SpawnableHost& host, const std::string& effectName,
    godot::String& error) -> Result
{
    auto frame = godot::Transform3D{};
    const auto converted = effectToHost(coordinates, {}, frame);
    if (converted != Result::Ok) return converted;
    coordinateFrame_ = frame;
    coordinates_ = coordinates;
    auto anyChildDraws = std::any_of(draws_->templates.begin(), draws_->templates.end(),
        [](const auto& item) { return !item.draws.empty() || !item.cpuParticles.empty(); });
    if (draws_->root.empty() && draws_->rootCpuParticles.empty() && !anyChildDraws && !procedural_->hasResources()) {
        return Result::Ok;
    }
    root_ = memnew(LiberaRenderScopeNode);
    auto rootName = godot::String("LiberaFxRootScope");
    auto suffix = std::uint64_t{2};
    while (owner.has_node(godot::NodePath(rootName))) {
        rootName = "LiberaFxRootScope_" + godot::String::num_uint64(suffix++);
    }
    root_->set_name(rootName);
    // Effect world is host world under the coordinate frame only: the owner's transform never applies
    // (an unconnected Draw Matrix is identity). The owner only keeps the scope's lifetime and visibility.
    root_->set_as_top_level(true);
    owner.add_child(root_);
    root_->set_transform(frame);
    root_->setRenderer(this);
    const auto proceduralResult = procedural_->attach(*root_, coordinates_, host, effectName, error);
    if (proceduralResult != Result::Ok)
    {
        return proceduralResult;
    }
    for (const auto& draw : draws_->root) {
        auto renderable = RenderInstance{};
        auto result = makeRenderable(*root_, draw, renderable);
        if (result != Result::Ok) {
            return result;
        }
        rootRenderables_.push_back(std::move(renderable));
    }
    for (const auto& draw : draws_->rootCpuParticles) {
        auto renderable = CpuParticleRenderInstance{};
        auto result = makeCpuRenderable(*root_, draw, renderable);
        if (result != Result::Ok) {
            return result;
        }
        rootCpuRenderables_.push_back(std::move(renderable));
    }
    return Result::Ok;
}

auto PackageRenderRenderer::placeEffectDraw(const CoordinateBasis& coordinates, const godot::Transform3D& effectDraw,
    godot::Transform3D& world, draw_order::Placement& placement) const -> Result
{
    auto result = effectToHost(coordinates, effectDraw, world, effectOrigin_.data());
    if (result != Result::Ok) return result;
    auto relative = godot::Transform3D{};
    result = effectToHost(coordinates, effectDraw, relative, effectOrigin_.data(), &drawAnchor_);
    if (result != Result::Ok) return result;
    placement = draw_order::placeRelative(relative, drawAnchor_);
    return Result::Ok;
}

auto PackageRenderRenderer::updateValues(SpawnableHost& host, double effectTime) -> Result
{
    if (!std::isfinite(effectTime) || effectTime < 0) {
        return Result::InvalidArgument;
    }
    // Draw order (sort-order.md): every draw of this update sorts from the owner's position.
    if (root_) sortAnchor_ = draw_order::anchorOf(root_->get_parent());
    drawAnchor_ = sortAnchor_;
    owner_ = bounds::ownerOf(root_ ? root_->get_parent() : nullptr, coordinates_); // bounds.md: the box's space
    // #144 stage 5: effect values are relative to the instance origin O; the root scope (and its child scopes) sit there.
    effectOrigin_ = effectOriginOf(host);
    if (auto frame = godot::Transform3D{}; effectToHost(coordinates_, {}, frame, effectOrigin_.data()) == Result::Ok)
    {
        coordinateFrame_ = frame;
        if (root_ && root_->is_inside_tree() && root_->get_global_transform() != frame) root_->set_global_transform(frame);
    }
    if (root_) visibility_.beginFrame(*root_, godot::Engine::get_singleton()->get_process_frames(), skipUnseen_); // #135: this frame's camera frustum
    auto result = procedural_->update(host, effectTime);
    if (result != Result::Ok)
    {
        return result;
    }
    if (gpu_)
    {
        result = gpu_->bindProceduralMaterials(*procedural_);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    if (!draws_->rootCpuParticles.empty())
    {
        if (!root_)
        {
            return Result::InvalidBinary;
        }
        result = updateCpuParticles(host, {}, draws_->rootCpuParticles, rootCpuRenderables_, *root_);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    if (!draws_->root.empty()) {
        if (rootHasRibbonTime_ && effectTime < rootLastRibbonTime_)
        {
            rootRibbonHistory_.reset();
        }
        result = updateScope(host, draws_->root, rootRenderables_, nullptr, effectTime,
            rootRibbonHistory_, rootRibbonHidden_, rootVisibleBeforeRibbonFailure_);
        if (result != Result::Ok) {
            return result;
        }
        rootLastRibbonTime_ = effectTime;
        rootHasRibbonTime_ = true;
    }
    const auto rootOwner = owner_;
    for (auto& child : children_) {
        auto definition = findTemplate(child.containerId.data());
        if (!definition) {
            return Result::InvalidBinary;
        }
        if (!child.node)
        {
            return Result::InvalidBinary;
        }
        auto scope = SpawnableScope{};
        scope.kind = SpawnableScopeKind::Instance;
        std::memcpy(scope.containerId, child.containerId.data(), child.containerId.size());
        scope.instanceId = child.instanceId;
        drawAnchor_ = scopeAnchor(host, child.containerId.data(), child.instanceId, sortAnchor_); // #262
        owner_ = rootOwner; // #262: a Fixed box sits at the instance's anchor (the owner's rotation and scale)
        owner_.transform.origin = drawAnchor_;
        const auto pause = host.scopePause(scope); // #515
        if (pause.can) child.startTime = pause.start;
        stillPicture_ = pause.picture;
        result = updateCpuParticles(host, scope, definition->cpuParticles,
            child.cpuRenderables, *child.node);
        if (result != Result::Ok)
        {
            return result;
        }
        auto localTime = effectTime - child.startTime;
        if (!std::isfinite(localTime) || localTime < -1e-8) {
            return Result::InvalidArgument;
        }
        localTime = std::max(0.0, localTime);
        if (child.hasRibbonTime && localTime < child.lastRibbonTime)
        {
            child.ribbonHistory.reset();
        }
        result = updateScope(host, definition->draws, child.renderables, &child,
            localTime, child.ribbonHistory, child.ribbonHidden,
            child.visibleBeforeRibbonFailure);
        stillPicture_ = 0;
        if (result != Result::Ok) {
            return result;
        }
        child.lastRibbonTime = localTime;
        child.hasRibbonTime = true;
    }
    drawAnchor_ = sortAnchor_;
    owner_ = rootOwner;
    synchronizePresentation();
    return Result::Ok;
}

auto PackageRenderRenderer::topologyRibbons() const -> godot::Dictionary
{
    auto vertices = godot::PackedFloat32Array{};
    auto computeUpdates = std::uint64_t{}, cpuUpdates = std::uint64_t{};
    auto fallback = std::uint32_t{LIBERA_TOPOLOGY_FALLBACK_NONE};
    auto backend = std::uint32_t{LIBERA_TOPOLOGY_BACKEND_PARENT};
    const auto add = [&](const RibbonRenderer& ribbon) {
        if (!ribbon.usesParticles()) return;
        const auto& status = ribbon.topologyStatus();
        computeUpdates += status.computeUpdates;
        cpuUpdates += status.cpuUpdates;
        if (status.fallback != LIBERA_TOPOLOGY_FALLBACK_NONE) fallback = status.fallback;
        backend = status.backend;
        ribbon.appendVertexFloats(vertices);
    };
    for (const auto& renderable : rootRenderables_)
        if (renderable.ribbon) add(*renderable.ribbon);
    for (const auto& child : children_)
        for (const auto& renderable : child.renderables)
            if (renderable.ribbon) add(*renderable.ribbon);
    auto result = godot::Dictionary{};
    result["backend"] = static_cast<std::int64_t>(backend);
    result["compute_updates"] = static_cast<std::int64_t>(computeUpdates);
    result["cpu_updates"] = static_cast<std::int64_t>(cpuUpdates);
    result["fallback"] = static_cast<std::int64_t>(fallback);
    result["fallback_name"] = godot::String(libera_topology_fallback_name(fallback));
    result["vertices"] = vertices;
    return result;
}

void PackageRenderRenderer::engineCounts(std::uint64_t& ribbonVertices, std::uint64_t& cpuActiveRecords,
                                         std::uint64_t& drawSkips) const
{
    ribbonVertices = 0;
    for (const auto& renderable : rootRenderables_)
        if (renderable.ribbon) ribbonVertices += renderable.ribbon->vertexCount();
    for (const auto& child : children_)
        for (const auto& renderable : child.renderables)
            if (renderable.ribbon) ribbonVertices += renderable.ribbon->vertexCount();
    cpuActiveRecords = cpuActiveRecords_;
    drawSkips = visibility_.totals().skipped;
}

auto PackageRenderRenderer::renderStats() const -> godot::Dictionary
{
    auto renderInstances = std::uint64_t{};
    auto ribbonUpdates = std::uint64_t{};
    auto ribbonVertices = std::uint64_t{};
    auto ribbonBounds = godot::AABB{};
    auto hasRibbonBounds = false;
    const auto addRibbonBounds = [&](const RibbonRenderer& ribbon) {
        if (ribbon.vertexCount() == 0) return;
        ribbonBounds = hasRibbonBounds ? ribbonBounds.merge(ribbon.bounds()) : ribbon.bounds();
        hasRibbonBounds = true;
    };
    auto allocatedDrawInstances = std::uint64_t{};
    auto allocatedRibbonInstances = std::uint64_t{};
    for (const auto& renderable : rootRenderables_) {
        if (renderable.ribbon || renderable.instance.isValid()) {
            ++renderInstances;
        }
        if (renderable.instance.isValid()) {
            ++allocatedDrawInstances;
        }
        if (renderable.ribbon) {
            ribbonUpdates += renderable.ribbon->surfaceUpdates();
            ribbonVertices += renderable.ribbon->vertexCount();
            addRibbonBounds(*renderable.ribbon);
            if (renderable.ribbon->hasAllocatedInstance()) {
                ++allocatedRibbonInstances;
            }
        }
    }
    for (const auto& child : children_) {
        for (const auto& renderable : child.renderables) {
            if (renderable.ribbon || renderable.instance.isValid()) {
                ++renderInstances;
            }
            if (renderable.instance.isValid()) {
                ++allocatedDrawInstances;
            }
            if (renderable.ribbon) {
                ribbonUpdates += renderable.ribbon->surfaceUpdates();
                ribbonVertices += renderable.ribbon->vertexCount();
                addRibbonBounds(*renderable.ribbon);
                if (renderable.ribbon->hasAllocatedInstance()) {
                    ++allocatedRibbonInstances;
                }
            }
        }
    }
    auto cpuBatchCount = rootCpuRenderables_.size();
    auto allocatedCpuInstances = std::uint64_t{};
    auto allocatedMultiMeshes = std::uint64_t{};
    auto mirroredBatches = std::uint64_t{};
    auto mirroredMembers = std::uint64_t{};
    auto viewCopies = std::uint64_t{}; // #300: the draws made once more for another view, and those with a material of their own
    auto viewCopyMaterials = std::uint64_t{};
    auto cpuDraws = std::uint64_t{}; // #652: those that draw now, without the ones that a batch draws
    const auto drawsItself = [](const auto& renderable) { return renderable.activeCount + renderable.mirrorCount > 0 && !(renderable.batchMember && renderable.batchMember->drawn); };
    const auto countCpuInstances = [&](const auto& renderables)
    {
        for (const auto& renderable : renderables)
        {
            for (const auto& copy : renderable.viewVariants)
            {
                if (!copy) continue;
                ++viewCopies;
                if (drawsItself(*copy)) ++cpuDraws;
                if (copy->drawMaterial != renderable.drawMaterial || copy->modelMesh != renderable.modelMesh) ++viewCopyMaterials;
            }
            if (renderable.instance.isValid())
            {
                ++allocatedCpuInstances;
                if (drawsItself(renderable)) ++cpuDraws;
            }
            if (renderable.multiMesh.isValid())
            {
                ++allocatedMultiMeshes;
            }
            // A model batch's mirrored MultiMesh (CpuParticleRenderInstance::mirrorMultiMesh).
            if (renderable.mirrorInstance.isValid()) ++allocatedCpuInstances;
            if (renderable.mirrorMultiMesh.isValid()) ++allocatedMultiMeshes;
            if (renderable.mirrorCount > 0)
            {
                ++mirroredBatches;
                mirroredMembers += renderable.mirrorCount;
            }
        }
    };
    countCpuInstances(rootCpuRenderables_);
    for (const auto& child : children_)
    {
        cpuBatchCount += child.cpuRenderables.size();
        countCpuInstances(child.cpuRenderables);
    }
    renderInstances += cpuBatchCount;
    auto allocatedInstances = allocatedDrawInstances + allocatedRibbonInstances +
        allocatedCpuInstances;
    auto scopeNodes = static_cast<std::uint64_t>(root_ ? 1 : 0) + children_.size();
    // #265 statistics stay truthful: the batches this renderer holds count here (instances and multimeshes too).
    const auto batches = cpu_sprite_batches::ownedStats(reinterpret_cast<std::uintptr_t>(this));
    renderInstances += batches.draws;
    allocatedInstances += batches.draws;
    allocatedMultiMeshes += batches.draws;
    auto stats = godot::Dictionary{};
    stats["render_server_instances"] = static_cast<std::int64_t>(renderInstances);
    stats["cpu_metaballs"] = metaballStats();
    stats["view_copies"] = static_cast<std::int64_t>(viewCopies);
    stats["view_copy_materials"] = static_cast<std::int64_t>(viewCopyMaterials);
    stats["draw_bounds"] = drawBoundsStats();
    stats["allocated_render_server_instances"] = static_cast<std::int64_t>(allocatedInstances);
    stats["allocated_draw_instances"] = static_cast<std::int64_t>(allocatedDrawInstances);
    stats["allocated_ribbon_instances"] = static_cast<std::int64_t>(allocatedRibbonInstances);
    stats["allocated_cpu_particle_instances"] = static_cast<std::int64_t>(allocatedCpuInstances);
    stats["allocated_render_server_multimeshes"] = static_cast<std::int64_t>(allocatedMultiMeshes);
    stats["cpu_multimesh_batches"] = static_cast<std::int64_t>(cpuBatchCount);
    stats["cpu_mirrored_model_batches"] = static_cast<std::int64_t>(mirroredBatches);
    stats["cpu_mirrored_model_members"] = static_cast<std::int64_t>(mirroredMembers);
    stats["ribbon_surface_updates"] = static_cast<std::int64_t>(ribbonUpdates);
    stats["ribbon_vertices"] = static_cast<std::int64_t>(ribbonVertices);
    // Scope-local bounds of all drawn ribbons (for tests).
    stats["ribbon_bounds"] = ribbonBounds;
    stats["effect_scope_nodes"] = static_cast<std::int64_t>(scopeNodes);
    stats["cpu_multimesh_buffer_uploads"] = static_cast<std::int64_t>(cpuBufferUploads_ + batches.draws);
    stats["cpu_particle_active_records"] = static_cast<std::int64_t>(cpuActiveRecords_);
    stats["cpu_particle_records_transferred"] = static_cast<std::int64_t>(cpuRecordsTransferred_ + batches.instances);
    stats["cpu_particle_bytes_transferred"] = static_cast<std::int64_t>(cpuBytesTransferred_ + batches.bytes);
    stats["cpu_sprite_gpu_draws"] = static_cast<std::int64_t>(cpuSpriteGpuDraws_ + batches.draws); // #151 fix 2b
    // #265: the batches this renderer holds (one of their members' renderers counts each).
    stats["cpu_draws"] = static_cast<std::int64_t>(cpuDraws + batches.draws);
    stats["cpu_sprite_batches"] = static_cast<std::int64_t>(batches.draws);
    stats["cpu_model_gpu_draws"] = static_cast<std::int64_t>(cpuModelGpuDraws_);   // #285 stage 2: MultiMesh route
    // #135: render data builds and skips of CPU particle draws (sprite, model, metaball, Direct Draw).
    stats["draw_builds"] = static_cast<std::int64_t>(visibility_.totals().built);
    stats["draw_skips"] = static_cast<std::int64_t>(visibility_.totals().skipped);
    stats["draws_skipping"] = static_cast<std::int64_t>(visibility_.skipping());
    return stats;
}

void PackageRenderRenderer::resetRibbonHistories()
{
    rootRibbonHistory_.reset();
    rootHasRibbonTime_ = false;
    for (auto& child : children_)
    {
        child.ribbonHistory.reset();
        child.hasRibbonTime = false;
    }
}

auto PackageRenderRenderer::currentRibbonCamera() const -> godot::Camera3D*
{
    auto* owner = root_ ? root_->get_parent() : nullptr;
    auto* camera = static_cast<godot::Camera3D*>(nullptr);
    // LiberaFxEffect exposes camera_path; the debug player uses the viewport.
    if (owner && owner->has_method("get_camera_path"))
    {
        auto value = owner->call("get_camera_path");
        if (value.get_type() == godot::Variant::NODE_PATH)
        {
            auto path = godot::NodePath{};
            path = value;
            if (!path.is_empty())
            {
                camera = godot::Object::cast_to<godot::Camera3D>(owner->get_node_or_null(path));
            }
        }
    }
    if (!camera)
    {
        auto* viewport = root_ ? root_->get_viewport() : nullptr;
        camera = viewport ? viewport->get_camera_3d() : nullptr;
    }
    return camera;
}

auto PackageRenderRenderer::updateInput(SpawnableHost& host, const Input& input,
    const VisualScope* child, std::array<double, 4>& values) const -> Result
{
    values = input.defaults;
    if (!input.connected) {
        return Result::Ok;
    }
    auto source = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result = child
        ? host.childValue(child->containerId.data(), child->instanceId,
            input.sourceNodeId.data(), source.data(), width)
        : host.rootValue(input.sourceNodeId.data(), source.data(), width);
    if (result != Result::Ok) {
        return result;
    }
    if (static_cast<std::size_t>(input.sourceComponent) + input.width > width) {
        return Result::InvalidBinary;
    }
    values = {};
    for (auto lane = std::size_t{}; lane < input.width; ++lane) {
        values[lane] = source[input.sourceComponent + lane];
        if (!std::isfinite(values[lane])) {
            return Result::NonFinite;
        }
    }
    return Result::Ok;
}

auto PackageRenderRenderer::missingRenderers(const std::uint8_t containerId[16]) const -> std::uint32_t
{
    const auto* definition = findTemplate(containerId);
    return definition ? missingDraws(definition->cpuParticles) : 0;
}

auto PackageRenderRenderer::handleEvent(const SpawnableHostEvent& event, PackageGpuRenderer* gpu,
    godot::String& gpuError) -> Result
{
    const auto proceduralResult = procedural_->handleEvent(event, gpuError);
    if (proceduralResult != Result::Ok)
    {
        return proceduralResult;
    }
    if (gpu) {
        auto result = gpu->handleEvent(event, gpuError);
        if (result != Result::Ok) {
            return result;
        }
    }
    if (event.kind == SpawnableHostEventKind::Spawn) {
        auto definition = findTemplate(event.containerId);
        if (!definition) {
            return Result::InvalidBinary;
        }
        if (definition->draws.empty() && definition->cpuParticles.empty()) {
            return Result::Ok;
        }
        if (findChild(event.containerId, event.instanceId) != children_.end() || !root_) {
            return Result::InvalidBinary;
        }
        auto child = VisualScope{};
        std::memcpy(child.containerId.data(), event.containerId, child.containerId.size());
        child.instanceId = event.instanceId;
        child.startTime = event.time;
        auto result = makeScope(*root_, definition->draws, child.node, child.renderables, child.containerId, child.instanceId);
        if (result != Result::Ok) {
            return result;
        }
        child.node->set_name(uuidString(event.containerId) + "_" +
            godot::String::num_uint64(event.instanceId));
        for (const auto& draw : definition->cpuParticles)
        {
            auto renderable = CpuParticleRenderInstance{};
            result = makeCpuRenderable(*child.node, draw, renderable, child.containerId, child.instanceId);
            if (result != Result::Ok)
            {
                if (auto* parent = child.node->get_parent())
                {
                    parent->remove_child(child.node);
                }
                child.node->queue_free();
                return result;
            }
            child.cpuRenderables.push_back(std::move(renderable));
        }
        children_.push_back(std::move(child));
    } else if (event.kind == SpawnableHostEventKind::Stop ||
               event.kind == SpawnableHostEventKind::Destroy) {
        auto child = findChild(event.containerId, event.instanceId);
        if (child != children_.end()) {
            removeChild(child);
        }
    } else if (event.kind == SpawnableHostEventKind::ForceTerminated) {
        if (event.instanceId == 0) {
            for (auto& child : children_) {
                if (child.node) {
                    if (auto* parent = child.node->get_parent()) {
                        parent->remove_child(child.node);
                    }
                    child.node->queue_free();
                }
            }
            children_.clear();
        } else {
            auto child = findChild(event.containerId, event.instanceId);
            if (child != children_.end()) {
                removeChild(child);
            }
        }
    }
    return Result::Ok;
}

auto PackageRenderRenderer::findTemplate(const std::uint8_t containerId[16]) const
    -> const TemplateDraws*
{
    auto found = std::find_if(draws_->templates.begin(), draws_->templates.end(),
        [containerId](const auto& item) { return sameId(item.containerId, containerId); });
    return found == draws_->templates.end() ? nullptr : &*found;
}

auto PackageRenderRenderer::findChild(const std::uint8_t* containerId,
    std::uint64_t instanceId) -> std::vector<VisualScope>::iterator
{
    return std::find_if(children_.begin(), children_.end(),
        [containerId, instanceId](const auto& item) {
            return item.instanceId == instanceId && sameId(item.containerId, containerId);
        });
}

void PackageRenderRenderer::removeChild(std::vector<VisualScope>::iterator child)
{
    if (child->node) {
        if (auto* parent = child->node->get_parent()) {
            parent->remove_child(child->node);
        }
        child->node->queue_free();
    }
    children_.erase(child);
}

void PackageRenderRenderer::clear() noexcept
{
    procedural_.reset();
    if (root_) {
        root_->setRenderer(nullptr);
    }
    resetRibbonHistories();
    children_.clear();
    rootRenderables_.clear();
    rootCpuRenderables_.clear();
    if (!root_) {
        return;
    }
    if (auto* parent = root_->get_parent()) {
        parent->remove_child(root_);
    }
    root_->queue_free();
    root_ = nullptr;
}

} // namespace liberafx::godot_adapter
