// CPU particle batches: Render Graph evaluation into MultiMesh instance data and bounds.
#include "LiberaFxGodotSurface.h"
#include "../Gpu/LiberaFxGodotRaster.h"
#include "LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotCameraProjection.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotProceduralMesh.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Host/LbSceneBindings.h"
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

namespace liberafx::godot_adapter {


using render_detail::sameId;
using render_detail::toReal;
// How far a mesh with this box reaches from its origin.
static auto radiusOf(const godot::AABB& box) -> double { return box.get_size().length() * 0.5 + box.get_center().length(); }
auto PackageRenderRenderer::updateCpuBounds(CpuParticleRenderInstance& renderable,
    const godot::Transform3D& instance) const -> bool
{
    // #285: GPU-written instances keep the box the chain resolved (updateCpuSpriteOnGpu); there is no CPU array to measure.
    if (renderable.instancesOnGpu) return renderable.boundsValid;
    const auto& basis = instance.basis;
    const auto determinant = basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0) {
        return false;
    }
    // Each MultiMesh's bounds in its own instance space (the mirrored one's members are mirrored too), then the
    // package box (bounds.md): Fixed replaces the measured box, Auto pads it.
    auto drawn = godot::AABB{}; // #605: both, in the space of the plain one
    auto some = false;
    const auto fit = [&](const InstanceRows& buffer, std::uint32_t count,
        const OwnedRenderingRid& multiMesh, const godot::Transform3D& space) {
    auto measured = godot::AABB{};
    const auto measure = !renderable.bounds.present || !renderable.bounds.fixed;
    const auto* values = buffer.ptr();
    for (auto index = std::uint32_t{}; measure && index < count; ++index) {
        const auto* data = values + static_cast<std::size_t>(index) * renderable.instanceStride;
        const auto center = godot::Vector3(data[3], data[7], data[11]);
        // The quad spans +-0.5 along its X and Y columns, all in the instance's local space.
        const auto width = std::hypot(static_cast<double>(data[0]), static_cast<double>(data[4]), static_cast<double>(data[8]));
        const auto height = std::hypot(static_cast<double>(data[1]), static_cast<double>(data[5]), static_cast<double>(data[9]));
        const auto depth = std::hypot(static_cast<double>(data[2]), static_cast<double>(data[6]), static_cast<double>(data[10]));
        auto radius = godot::real_t{};
        // A model reaches its mesh radius times its longest scaled axis.
        const auto reach = renderable.modelMesh.is_valid()
            ? renderable.modelRadius * std::max({width, height, depth}) : 0.5 * std::hypot(width, height);
        if (!toReal(reach, radius))
        {
            return false;
        }
        const auto padding = godot::Vector3(radius, radius, radius);
        const auto particleBounds = godot::AABB(center - padding, padding * 2);
        measured = index == 0 ? particleBounds : measured.merge(particleBounds);
    }
    if (measure && count > 0 && renderable.vertexReach > 0)
    {
        // The material moves the vertices in the world: how long that way can be on each axis of this space.
        const auto inverse = space.basis.inverse();
        const auto grow = godot::Vector3(inverse.rows[0].length(), inverse.rows[1].length(), inverse.rows[2].length()) *
            static_cast<godot::real_t>(renderable.vertexReach);
        measured = godot::AABB(measured.position - grow, measured.size + grow * 2);
    }
    if (count > 0) {
        auto* server = godot::RenderingServer::get_singleton();
        if (!server || !bounds::resolve(renderable.bounds, owner_, space, measured, measured)) {
            return false;
        }
        server->multimesh_set_custom_aabb(multiMesh.get(), measured);
        const auto here = &multiMesh == &renderable.multiMesh ? measured : kMirror.xform(measured);
        drawn = some ? drawn.merge(here) : here;
        some = true;
    }
    return true;
    };
    if (!fit(renderable.buffer, renderable.activeCount, renderable.multiMesh, instance) ||
        (renderable.mirrorMultiMesh.isValid() &&
            !fit(renderable.mirrorBuffer, renderable.mirrorCount, renderable.mirrorMultiMesh, instance * kMirror)))
    {
        return false;
    }
    if (some) renderable.cullBox = drawn;
    renderable.boundsBasis = basis;
    return true;
}

// The mirrored MultiMesh of a model batch, created with the model's mesh and material the first
// time a particle's placement is mirrored, and grown with the batch.
auto PackageRenderRenderer::reserveMirror(CpuParticleRenderInstance& renderable, godot::Node3D& node, bool cpuArray) -> Result
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return Result::InvalidArgument;
    if (!renderable.mirrorMultiMesh.isValid())
    {
        renderable.mirrorMultiMesh = OwnedRenderingRid(server->multimesh_create());
        renderable.mirrorInstance = OwnedRenderingRid(server->instance_create());
        if (!renderable.mirrorMultiMesh.isValid() || !renderable.mirrorInstance.isValid()) return Result::InsufficientWork;
        if (renderable.modelMesh.is_valid()) server->multimesh_set_mesh(renderable.mirrorMultiMesh.get(), renderable.modelMesh->get_rid());
        server->instance_set_base(renderable.mirrorInstance.get(), renderable.mirrorMultiMesh.get());
        if (renderable.layer) renderable.layer->apply(renderable.mirrorInstance.get()); // the slot's layer (#132)
        auto world = worldOf(node);
        server->instance_set_scenario(renderable.mirrorInstance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
        renderable.setShadows(renderable.mirrorInstance);
        draw_order::jumped(renderable.mirrorInstance.get()); // to its first place
        // A Procedural Model's material; an Engine Model's are on its mesh.
        if (renderable.drawMaterial.is_valid())
            server->instance_geometry_set_material_override(renderable.mirrorInstance.get(), renderable.drawMaterial->get_rid());
        renderable.mirrorCapacity = 0;
    }
    if (renderable.mirrorCapacity < renderable.capacity)
    {
        render_detail::allocateInstances(*server, renderable.mirrorMultiMesh.get(), static_cast<std::int32_t>(renderable.capacity));
        renderable.mirrorCapacity = renderable.capacity;
    }
    // #285: the CPU member array only on the CPU path (released on the GPU route, as the plain one is).
    const auto size = static_cast<std::int64_t>(cpuArray ? renderable.mirrorCapacity * renderable.instanceStride : 0);
    if (cpuArray ? renderable.mirrorBuffer.size() < size : renderable.mirrorBuffer.size() > 0)
    {
        renderable.mirrorBuffer.resize(size);
        if (renderable.mirrorBuffer.size() != size) return Result::InsufficientWork;
    }
    return Result::Ok;
}

auto PackageRenderRenderer::materialReadsLodFade(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) -> bool
{
    // Only a draw with levels fades; a slot is one texture for every camera (§8.2.8).
    if (!draw.sort.levels.table || draw.sort.levels.entry < 0 || renderable.renderTarget || renderable.layer) return false;
    return lod_fade_material::reads(renderable.drawMaterial.is_valid() ? renderable.drawMaterial
            : godot::Ref<godot::Material>(renderable.spriteMaterial)) ||
        (draw.model && draw.proceduralModel.empty() && draw.proceduralMaterial.empty() && lod_fade_material::reads(renderable.modelMesh));
}

auto PackageRenderRenderer::updateCpuParticles(SpawnableHost& host, const SpawnableScope& scope,
    const std::vector<CpuParticleDraw>& draws,
    std::vector<CpuParticleRenderInstance>& renderables, godot::Node3D& node) -> Result
{
    if (draws.size() != renderables.size()) {
        return Result::InvalidBinary;
    }
    scopeCpuRenderables_ = &renderables;
    for (auto index = std::size_t{}; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        auto& renderable = renderables[index];
        if (draw.light) // #150: no batch instance; each chosen particle is a light of the engine
        {
            if (const auto result = updateCpuLights(host, scope, draw, renderable, node); result != Result::Ok) return result;
            continue;
        }
        if (draw.project)
        {
            if (const auto result = updateCpuProject(host, scope, draw, renderable, node); result != Result::Ok) return result;
            continue;
        }
        if (draw.decal)
        {
            // #254 (quality-lod.md §8.1.5): no camera's band draws the decals: nothing is built and none is shown.
            if (draw.sort.levels.table && draw.sort.levels.entry >= 0 && renderable.decalKey != 0 && renderable.hasPlaced)
            {
                const auto quality = host.hostQuality();
                const auto off = !draw_order::drawnAnywhere(draw.sort, renderable.decalKey, host.coordinateBasis().unitsPerMetre,
                    renderable.placed.origin,
                    lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
                if (off)
                {
                    buildCpuDraw(scope, draw, renderable, true); // marks it off (quality/LOD)
                    renderable.activeCount = 0;
                    showCpuDecals(renderable, node, false, false);
                    renderable.picture = 0;
                    continue;
                }
            }
            // #171 engine decals: no batch instance; each particle places its own decal (LiberaFxGodotCpuDecals.cpp).
            if (renderable.rests(stillPicture_)) continue; // #515
            renderable.picture = stillPicture_;
            const auto result = updateCpuDecals(host, scope, draw, renderable, node);
            if (result != Result::Ok) return result;
            continue;
        }
        if (!renderable.instance.isValid() || (!draw.metaball && !renderable.multiMesh.isValid()) ||
            (draw.metaball && renderable.metaballMesh.is_null())) {
            return Result::InvalidBinary;
        }
        if (draw.metaball)
        {
            // #135: not in view for 2 frames; #236: no camera's band draws it (hidden until its next build).
            const auto off = cpuDrawOff(host, draw, renderable);
            if (!buildCpuDraw(scope, draw, renderable, off))
            {
                // Its layers are set when it is built: hide it so no camera shows the surface not built this frame.
                if (off)
                {
                    godot::RenderingServer::get_singleton()->instance_set_layer_mask(renderable.instance.get(), 0u);
                    for (auto& variant : renderable.viewVariants)
                        if (variant && variant->instance.isValid())
                            godot::RenderingServer::get_singleton()->instance_set_layer_mask(variant->instance.get(), 0u);
                }
                renderable.picture = 0;
                continue;
            }
            if (renderable.rests(stillPicture_)) continue; // #515
            renderable.picture = stillPicture_;
            // The fused surface: its own draw transform, Render View and mesh (LiberaFxGodotCpuMetaball.cpp). #285 a
            // surface whose Render Graph reads the camera is built once per camera that draws it, one whose material
            // reads LOD Fade once per value its cameras see; each shows to its group's cameras.
            const auto key = lodKey(renderable);
            const auto materialFades = materialReadsLodFade(draw, renderable); // #285: each surface's own value
            if (materialFades) lod_views::markFades(key);
            constexpr auto kReadsView = draw::kLbViewDependentViewRows | draw::kLbViewDependentProjection;
            const auto perCamera = (draw.viewDependent & kReadsView) != 0 && !renderable.renderTarget && !renderable.layer;
            if (!perCamera) lod_views::splitsByFade(key);
            const auto groups = perCamera ? lod_views::splitsByCamera(key, draw.sort.viewLayer) : lod_views::viewVariants(key);
            if (renderable.viewVariants.size() > static_cast<std::size_t>(groups - 1))
                renderable.viewVariants.resize(static_cast<std::size_t>(groups - 1));
            {
                const lod_views::ScopedVariant scoped(0);
                const auto result = updateCpuMetaball(host, scope, draw, renderable, node);
                if (result != Result::Ok) return result;
                if (materialFades) lod_fade_material::apply(renderable.instance.get(), key);
            }
            if (perCamera && (groups > 1 || renderable.cameraSplit))
            {
                // Group 0 shows to its camera only while the surface splits; after, the layers it has unsplit.
                const auto mask = groups > 1 ? lod_views::variantMask(key, 0)
                    : draw.sort.levels.table ? 0u : draw.sort.viewLayer != 0 ? draw.sort.viewLayer : 1u;
                if (mask != 0) godot::RenderingServer::get_singleton()->instance_set_layer_mask(renderable.instance.get(), mask);
                renderable.cameraSplit = groups > 1;
            }
            auto container = std::array<std::uint8_t, 16>{};
            if (scope.kind == SpawnableScopeKind::Instance)
                std::copy(std::begin(scope.containerId), std::end(scope.containerId), container.begin());
            for (auto group = 1; group < groups; ++group)
            {
                auto& slot = renderable.viewVariants.size() >= static_cast<std::size_t>(group)
                    ? renderable.viewVariants[static_cast<std::size_t>(group - 1)]
                    : renderable.viewVariants.emplace_back();
                if (!slot)
                {
                    slot = std::make_unique<CpuParticleRenderInstance>();
                    const auto made = makeCpuRenderable(node, draw, *slot, container, scope.instanceId, &renderable);
                    if (made != Result::Ok) return made;
                    slot->fadeKey = key;
                }
                const lod_views::ScopedVariant scoped(group);
                const auto result = updateCpuMetaball(host, scope, draw, *slot, node);
                if (result != Result::Ok) return result;
                if (materialFades) lod_fade_material::apply(slot->instance.get(), key);
                godot::RenderingServer::get_singleton()->instance_set_layer_mask(slot->instance.get(), lod_views::variantMask(key, group));
                // #135 looks at one box for the whole draw: every camera's surface is in it, an empty one clears it (built).
                const auto empty = renderable.cullBox.size == godot::Vector3() || slot->cullBox.size == godot::Vector3();
                renderable.cullBox = empty ? godot::AABB{} : renderable.cullBox.merge(slot->cullBox);
            }
            continue;
        }
        // #144 stage 5 … the draw itself (updateCpuParticleDraw). A draw whose material reads LOD Fade (quality-lod.md §8.2.9)
        // has one set of render data per value its cameras see (one while they agree), each shown to its group's cameras.
        const auto key = lodKey(renderable);
        // #285 (camera-views.md "Per-view evaluation"): a sprite on the GPU sprite chain whose Render Graph reads the
        // camera, or that sorts by View Depth / Distance, gets one set of render data per camera instead, each built
        // on the GPU with that camera's view.
        constexpr auto kPerCamera = draw::kLbViewDependentViewRows | draw::kLbViewDependentProjection | draw::kLbViewDependentSort;
        // A slot is not per camera, and a slot layer view copies the main camera (#132): one set of render data there.
        const auto perCamera = (draw.viewDependent & kPerCamera) != 0 && !renderable.renderTarget && !renderable.layer &&
            cpuSpriteOnGpu(draw, renderable);
        const auto materialFades = materialReadsLodFade(draw, renderable); // #285: each instance's own value
        if (materialFades) lod_views::markFades(key);
        if (!renderable.renderTarget && !renderable.layer && !perCamera) lod_views::splitsByFade(key);
        const auto groups = perCamera ? lod_views::splitsByCamera(key, draw.sort.viewLayer)
            : renderable.renderTarget || renderable.layer ? 1 : lod_views::viewVariants(key);
        if (renderable.viewVariants.size() > static_cast<std::size_t>(groups - 1))
            renderable.viewVariants.resize(static_cast<std::size_t>(groups - 1));
        renderable.cameraMask = perCamera && groups > 1 ? lod_views::variantMask(key, 0) : 0u;
        {
            const lod_views::ScopedVariant scoped(0);
            const auto result = updateCpuParticleDraw(host, scope, draw, renderable, node);
            if (result != Result::Ok) return result;
            if (materialFades)
            {
                lod_fade_material::apply(renderable.instance.get(), key);
                lod_fade_material::apply(renderable.mirrorInstance.get(), key);
            }
        }
        if (perCamera && (groups > 1 || renderable.cameraSplit))
        {
            // Group 0 shows to its camera only while the draw splits; after, the layers placeSortedDraws leaves it.
            auto* server = godot::RenderingServer::get_singleton();
            const auto mask = groups > 1 ? lod_views::variantMask(key, 0)
                : draw.sort.levels.table ? 0u : draw.sort.viewLayer != 0 ? draw.sort.viewLayer : 1u;
            if (mask != 0 && !renderable.skipped)
            {
                server->instance_set_layer_mask(renderable.instance.get(), mask);
                if (renderable.mirrorInstance.isValid()) server->instance_set_layer_mask(renderable.mirrorInstance.get(), mask);
            }
            renderable.cameraSplit = groups > 1;
        }
        if (renderable.skipped)
        {
            // Built nothing this frame: no camera shows its groups' copies either.
            for (auto& variant : renderable.viewVariants)
            {
                if (variant && variant->instance.isValid())
                    godot::RenderingServer::get_singleton()->instance_set_layer_mask(variant->instance.get(), 0u);
                // #303: a batched copy leaves and stays with the draw (off, or only out of view; updateCpuParticleDraw).
                if (variant && variant->batchMember && renderable.batchMember &&
                    variant->batchMember->visible != renderable.batchMember->visible)
                {
                    variant->batchMember->visible = renderable.batchMember->visible;
                    cpu_sprite_batches::touch(*variant->batchMember);
                }
            }
            continue;
        }
        auto container = std::array<std::uint8_t, 16>{};
        if (scope.kind == SpawnableScopeKind::Instance) std::copy(std::begin(scope.containerId), std::end(scope.containerId), container.begin());
        for (auto group = 1; group < groups; ++group)
        {
            auto& slot = renderable.viewVariants.size() >= static_cast<std::size_t>(group)
                ? renderable.viewVariants[static_cast<std::size_t>(group - 1)]
                : renderable.viewVariants.emplace_back();
            if (!slot)
            {
                slot = std::make_unique<CpuParticleRenderInstance>();
                const auto made = makeCpuRenderable(node, draw, *slot, container, scope.instanceId, &renderable);
                if (made != Result::Ok) return made;
                slot->fadeKey = key;
            }
            slot->cameraMask = perCamera ? lod_views::variantMask(key, group) : 0u;
            const lod_views::ScopedVariant scoped(group);
            const auto result = updateCpuParticleDraw(host, scope, draw, *slot, node);
            if (result != Result::Ok) return result;
            if (materialFades)
            {
                lod_fade_material::apply(slot->instance.get(), key);
                lod_fade_material::apply(slot->mirrorInstance.get(), key);
            }
            auto* server = godot::RenderingServer::get_singleton();
            const auto mask = lod_views::variantMask(key, group);
            server->instance_set_layer_mask(slot->instance.get(), mask);
            if (slot->mirrorInstance.isValid()) server->instance_set_layer_mask(slot->mirrorInstance.get(), mask);
        }
    }
    return Result::Ok;
}

auto PackageRenderRenderer::updateCpuParticleDraw(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    const auto instanceStride = renderable.instanceStride;
    renderable.skipped = true;
    // #144 stage 5: the draw in effect space (relative to O; the scope's identity without a Draw Matrix).
    auto effectDraw = godot::Transform3D{};
    if (!draw.drawRows.empty()) {
        auto rows = std::array<std::array<double, 4>, 4>{};
        for (auto row = 0u; row < 4; ++row) {
            auto width = std::uint8_t{};
            const auto result = scope.kind == SpawnableScopeKind::Effect
                ? host.rootValue(draw.drawRows[row].data(), rows[row].data(), width)
                : host.childValue(scope.containerId, scope.instanceId, draw.drawRows[row].data(), rows[row].data(), width);
            if (result != Result::Ok || width != 4) return Result::InvalidValueType;
            for (const auto value : rows[row]) if (!std::isfinite(value)) return Result::NonFinite;
        }
        const auto basis = godot::Basis(godot::Vector3(rows[0][0], rows[1][0], rows[2][0]),
            godot::Vector3(rows[0][1], rows[1][1], rows[2][1]), godot::Vector3(rows[0][2], rows[1][2], rows[2][2]));
        effectDraw = godot::Transform3D(basis, godot::Vector3(rows[0][3], rows[1][3], rows[2][3]));
    }
    // #162: the Draw Matrix's linear part, so sprite quads keep their size under a scaled Draw Matrix.
    // A singular Draw Matrix (scale 0, a flattened axis) is placed by its position only; the Render Graph still reads the
    // whole matrix, so the outputs are those of Unreal and Unity: a model shrinks away, and nothing fails.
    const auto placeDraw = draw_order::placeableDraw(effectDraw);
    const auto drawLinear = placeDraw.basis;
    const auto drawLinearInverse = drawLinear.inverse();
    // #162: the Render Graph runs in effect world (the Draw Matrix in its context), as in Unreal and Unity, so camera
    // distances, velocities and world-space sizes do not change with the owner's scale. Its outputs are taken back
    // into the draw space the instance places.
    const auto evalInverse = placeDraw.affine_inverse();
    // Draw order (sort-order.md): the instance sits at the sort anchor; particle positions shift into it.
    auto drawTransform = godot::Transform3D{};
    auto placement = draw_order::Placement{};
    if (const auto placed = placeEffectDraw(host.coordinateBasis(), placeDraw, drawTransform, placement); placed != Result::Ok)
        return placed;
    // #151 fix 2b: on the GPU sprite chain the instance sits at the anchor with an identity basis; the kernel writes
    // host-space quads relative to it (effectToInstance), as the GPU Sprite Renderer's node does. #344: so do the quads
    // the CPU writes: a mirroring basis on the instance would cull one-sided quads (Compatibility). A model the CPU writes
    // sits in the draw space; one the GPU chain writes has the Draw Matrix in its rows already.
    const auto onGpu = cpuSpriteOnGpu(draw, renderable);
    const auto instanceTransform = !draw.model || onGpu ? godot::Transform3D(godot::Basis(), placement.instance.origin) : placement.instance;
    draw_order::moveInstance(renderable.instance.get(), renderable.placed, instanceTransform);
    if (renderable.fadeKey == 0) // #249: a group's copy gets its group's cameras from updateCpuParticles
    {
        const auto quality = host.hostQuality(); // #146/#185 LOD view layers of a limited draw, every frame
        draw_order::applyInstance(renderable.instance.get(), draw.sort, host.coordinateBasis().unitsPerMetre,
            &placement.instance.origin,
            lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    }
    else draw_order::applyStackPlace(renderable.instance.get(), draw.sort, host.coordinateBasis().unitsPerMetre);
    if (renderable.mirrorInstance.isValid())
        draw_order::moveInstance(renderable.mirrorInstance.get(), renderable.placed * kMirror, instanceTransform * kMirror);
    renderable.drawWorld = drawTransform;
    renderable.hasDrawWorld = !draw.drawRows.empty();
    renderable.placed = instanceTransform;
    renderable.sortShift = placement.shift;
    renderable.hasPlaced = true;
    // #135: the instance follows its draw transform; its render data is built only when seen (or refreshed).
    // #236: off while no camera's band draws it (its layer mask, set above, already hides it).
    // #249 a group's copy builds when its draw does (one visibility entry per draw).
    const auto off = renderable.fadeKey == 0 && cpuDrawOff(host, draw, renderable);
    renderable.skipped = renderable.fadeKey == 0 && !buildCpuDraw(scope, draw, renderable, off);
    // #265: a batched draw no camera's band draws (#236) or the budget hides (#233) leaves its batch until it builds again;
    // one only off screen (#135) stays in it with its last frame, as its own instance would.
    if (renderable.batchMember && renderable.batchMember->visible == off)
    {
        renderable.batchMember->visible = !off;
        cpu_sprite_batches::touch(*renderable.batchMember);
    }
    if (renderable.skipped)
    {
        renderable.picture = 0;
        return Result::Ok;
    }
    // #515: its scope stands still and so does its place: what was written last is what is drawn.
    if (renderable.rests(stillPicture_) && renderable.pictureAt == instanceTransform &&
        renderable.pictureShift == placement.shift) return Result::Ok;
    renderable.picture = stillPicture_;
    renderable.pictureAt = instanceTransform;
    renderable.pictureShift = placement.shift;
    if (draw.model && (draw.proceduralModel.empty() || draw.engineMaterialOnProcedural()))
    {
        const auto inputs = updateCpuModelInputs(host, scope, draw, renderable);
        if (inputs != Result::Ok)
        {
            return inputs;
        }
    }
    const std::uint8_t* containerPtr = scope.kind == SpawnableScopeKind::Instance ? scope.containerId : nullptr;
    // A Procedural Material sprite blends as its material says (resolved once its scope exists).
    if (procedural_ && !draw.model && !draw.proceduralMaterial.empty() && !renderable.proceduralBlendResolved)
    {
        auto blend = procedural_adapter::Blend::Alpha;
        auto doubleSided = true;
        auto lodFade = false;
        if (procedural_->resolveMaterialFormat(containerPtr, scope.instanceId, draw.proceduralMaterial, blend, doubleSided, &lodFade))
        {
            renderable.spriteMaterial->set_shader(sprites::proceduralCpuShader(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), lodFade));
            renderable.proceduralBlendResolved = true;
        }
    }
    // A Procedural Model: its scope's mesh, drawn with its Procedural Material (or white) times the color.
    if (draw.model && !draw.proceduralModel.empty() && renderable.modelMesh.is_null())
    {
        auto mesh = godot::Ref<godot::Mesh>{};
        auto blend = procedural_adapter::Blend::Alpha;
        auto doubleSided = true;
        auto lodFade = false;
        if (!procedural_ || !procedural_->resolveModelMesh(containerPtr, scope.instanceId, draw.proceduralModel, mesh) ||
            (!draw.proceduralMaterial.empty() &&
                !procedural_->resolveMaterialFormat(containerPtr, scope.instanceId, draw.proceduralMaterial, blend, doubleSided, &lodFade)))
        {
            return Result::InvalidBinary;
        }
        if (mesh->get_surface_count() == 0) return Result::Ok; // its Point Set has no points yet: nothing to draw
        const auto engine = draw.engineMaterialOnProcedural(); // #380: made with the draw
        const auto* animation = procedural_->modelAnimation(containerPtr, scope.instanceId, draw.proceduralModel); // #351
        if (!engine && renderable.spriteMaterial.is_null()) // else a view's copy with the first one's (#300)
        {
            renderable.spriteMaterial.instantiate();
            renderable.spriteMaterial->set_shader(sprites::proceduralModelShader(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), doubleSided, lodFade,
                renderable.parameters != nullptr, animation != nullptr));
            renderable.spriteMaterial->set_shader_parameter("libera_own_model", true);
            if (animation) animation->bind(renderable.spriteMaterial);
            draw_order::prioritize(renderable.spriteMaterial, draw.sort);
        }
        if (!engine) renderable.drawMaterial = renderable.spriteMaterial;
        renderable.modelMesh = mesh;
        // A model that moves in its shader leaves the box of its resting mesh.
        if (animation) renderable.modelRadius = radiusOf(godot::AABB(animation->boxMin, animation->boxSize));
        renderable.modelCanGrow = !animation;
        auto* server = godot::RenderingServer::get_singleton();
        server->multimesh_set_mesh(renderable.multiMesh.get(), mesh->get_rid());
        server->instance_geometry_set_material_override(renderable.instance.get(), renderable.drawMaterial->get_rid());
    }
    if (renderable.modelCanGrow) renderable.modelRadius = radiusOf(ProceduralMesh::boxOf(renderable.modelMesh));
    // #380: an engine's mesh, drawn with the Procedural Material on every surface.
    if (draw.proceduralOnEngineModel() && renderable.drawMaterial.is_null())
    {
        auto blend = procedural_adapter::Blend::Alpha;
        auto doubleSided = true;
        auto lodFade = false;
        if (!procedural_ || !procedural_->resolveMaterialFormat(containerPtr, scope.instanceId, draw.proceduralMaterial, blend, doubleSided, &lodFade))
            return Result::InvalidBinary;
        if (renderable.spriteMaterial.is_null()) // else a view's copy with the first one's (#300)
        {
            renderable.spriteMaterial.instantiate();
            renderable.spriteMaterial->set_shader(sprites::proceduralModelShader(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), doubleSided, lodFade,
                renderable.parameters != nullptr, false));
            draw_order::prioritize(renderable.spriteMaterial, draw.sort);
        }
        renderable.drawMaterial = renderable.spriteMaterial;
        godot::RenderingServer::get_singleton()->instance_geometry_set_material_override(renderable.instance.get(), renderable.drawMaterial->get_rid());
    }
    if (draw.model && !draw.proceduralMaterial.empty() &&
        !procedural_->bindMaterial(containerPtr, scope.instanceId, draw.proceduralMaterial, renderable.spriteMaterial))
    {
        return Result::InvalidBinary;
    }
    auto count = std::size_t{};
    auto result = host.cpuParticleCount(scope, draw.systemNodeId.data(), count);
    if (result != Result::Ok) {
        return result;
    }
    const auto sourceCount = count;
    const auto parts = draw.hasSpriteAnimation ? draw.spriteAnimation.partCount() : 1;
    count *= parts;
    if (count > renderable.capacity) {
        auto capacity = std::max(std::uint32_t{1}, renderable.capacity);
        while (capacity < count) capacity *= 2;
        auto* server = godot::RenderingServer::get_singleton();
        if (!server) {
            return Result::InvalidArgument;
        }
        // Transform, then INSTANCE_CUSTOM = the Render Graph color (sprites and models alike).
        render_detail::allocateInstances(*server, renderable.multiMesh.get(), static_cast<std::int32_t>(capacity));
        renderable.capacity = capacity;
    }
    // #285: the CPU instance array exists only on the CPU path; on the GPU sprite chain the kernel writes the
    // MultiMesh buffer, so the array is released (the parity test switches paths on the same renderable).
    {
        const auto bufferSize = static_cast<std::int64_t>(onGpu ? instanceStride : renderable.capacity * instanceStride);
        if (onGpu ? renderable.buffer.size() > bufferSize : renderable.buffer.size() < bufferSize)
        {
            renderable.buffer.resize(bufferSize);
            if (renderable.buffer.size() != bufferSize) return Result::InsufficientWork;
        }
    }
    if (count == 0) {
        renderable.batchMember.reset(); // #303: else the batch goes on drawing the last particles
        godot::RenderingServer::get_singleton()->multimesh_set_visible_instances(
            renderable.multiMesh.get(), 0);
        if (renderable.mirrorMultiMesh.isValid())
            godot::RenderingServer::get_singleton()->multimesh_set_visible_instances(renderable.mirrorMultiMesh.get(), 0);
        renderable.activeCount = 0;
        renderable.mirrorCount = 0;
        renderable.boundsValid = false;
        if (renderable.renderTarget) renderable.renderTarget->clear();
        return Result::Ok;
    }
    if (!draw.model && !draw.proceduralMaterial.empty())
    {
        if (!procedural_->bindMaterial(scope.kind == SpawnableScopeKind::Instance ? scope.containerId : nullptr,
                scope.instanceId, draw.proceduralMaterial, renderable.spriteMaterial, &renderable.localTime)) // #300
        {
            return Result::InvalidBinary;
        }
        // #265: a batch member lets go of last frame's frame (its values) and extras (the render thread has drawn them),
        // so writing this frame's does not copy the whole array first (copy on write).
        if (renderable.batchMember)
        {
            renderable.batchMember->frame.reset();
            renderable.batchMember->extras = godot::PackedByteArray{};
            if (renderable.gpuSprites) renderable.gpuSprites->releaseFrameValues();
        }
        const auto rows = procedural::particleMaterialRows(count);
        renderable.particleMaterialBytes.resize(static_cast<std::int64_t>(rows * procedural::kLbParticleMaterialColumns * sizeof(LiberaParticleMaterialValues)));
    }
    const auto extraCount = draw.materialCustomSlots.size() > 16 ? draw.materialCustomSlots.size() - 16 : 0;
    auto extraLayout = procedural::ParticleCustomTextureLayout{};
    if (!draw.model && !draw.proceduralMaterial.empty() && extraCount)
    {
        auto* device = raster::device();
        if (!device) return Result::UnsupportedBinary;
        extraLayout = procedural::particleCustomTextureLayout(sourceCount, extraCount, device->limit_get(godot::RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));
        if (!extraLayout) return Result::InsufficientWork;
        renderable.particleExtraBytes.resize(extraLayout.width * extraLayout.height * 16);
        renderable.particleExtraBytes.fill(0);
        renderable.particleExtraBatch.resize(256 * extraCount);
    }
    auto* buffer = renderable.buffer.ptrw();
    const auto basis = drawTransform.basis;
    if (!std::isfinite(basis.determinant()) || basis.determinant() == 0) {
        return Result::InvalidArgument;
    }
    if (!renderable.renderEvaluator || !draw.renderGraph) {
        return Result::InvalidBinary;
    }
    const auto& graph = *draw.renderGraph;
    const auto customStride = static_cast<std::size_t>(graph.customSlotCount());
    const auto stride = static_cast<std::size_t>(graph.stride());
    renderable.renderParticles.resize(sourceCount);
    renderable.renderCustom.resize(sourceCount * customStride);
    renderable.renderOutputs.resize(sourceCount * stride);
    if (!draw.model) renderable.channels.resize(count * sprites::kLbChannelFloats);
    std::array<LiberaParticleMaterialValues,256> materialBatch;
    for (auto first = std::size_t{}; first < sourceCount; first += 256)
    {
        const auto chunk = std::min(std::size_t{256}, sourceCount - first);
        std::size_t written = 0;
        result = host.cpuParticleReadRender(scope, draw.systemNodeId.data(), first, renderable.renderParticles.data() + first, chunk,
            written, customStride ? renderable.renderCustom.data() + first * customStride : nullptr, customStride);
        if (result != Result::Ok || written != chunk)
        {
            return result == Result::Ok ? Result::InvalidBinary : result;
        }
        if (!draw.model && !draw.proceduralMaterial.empty())
        {
            result = host.cpuParticleReadMaterial(scope, draw.systemNodeId.data(), first, materialBatch.data(), materialBatch.size(), written,
                draw.materialCustomSlots.empty() ? nullptr : draw.materialCustomSlots.data());
            if (result != Result::Ok || written != chunk)
            {
                return result == Result::Ok ? Result::InvalidBinary : result;
            }
            // #300: the colour of these values is free (the Render Graph's colour wins over it): it carries the local time.
            for (auto index = std::size_t{}; index < chunk; ++index)
            {
                auto& color = materialBatch[index].color;
                color[0] = renderable.localTime;
                color[1] = color[2] = color[3] = 1;
            }
            for (auto part = std::size_t{}; part < parts; ++part)
            {
                std::memcpy(renderable.particleMaterialBytes.ptrw() + (part * sourceCount + first) * sizeof(LiberaParticleMaterialValues),
                    materialBatch.data(), chunk * sizeof(LiberaParticleMaterialValues));
            }
            if (extraCount)
            {
                result = host.cpuParticleReadMaterialCustom(scope, draw.systemNodeId.data(), first, draw.materialCustomSlots.data() + 16,
                    extraCount, renderable.particleExtraBatch.data(), 256, written);
                if (result != Result::Ok || written != chunk) return result == Result::Ok ? Result::InvalidBinary : result;
                std::memcpy(renderable.particleExtraBytes.ptrw() + first * extraCount * sizeof(float),
                    renderable.particleExtraBatch.data(), written * extraCount * sizeof(float));
            }
        }
    }
    // The Render View: the current camera in the instance's local space (the space the
    // particles are drawn in), columns Right, Up, Forward and Position. Godot cameras look down -Z.
    auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto projection = defaultHostProjection();
    auto* viewport = node.get_viewport();
    // #128: a scope in another Render View evaluates for the camera that draws it; #285 a draw split per camera, for
    // the current group's camera.
    auto* chosen = render_views::cameraFor(draw.sort.view, &node, !draw.target.slot.empty() ? render_views::effectCamera(&node) // one picture of it for every camera (#647)
        : viewport ? viewport->get_camera_3d() : nullptr);
    if (const auto id = lod_views::variantCamera(lodKey(renderable)))
        if (auto* own = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(id))) chosen = own;
    if (auto* camera = chosen)
    {
        // #144 stage 5: through the placement (draw = instance x shift, instance at the sort anchor), so a far
        // effect's camera is taken relative to the anchor, not from world coordinates a million units out.
        const auto local = placeDraw * (godot::Transform3D(godot::Basis(), -placement.shift) *
            (placement.instance.affine_inverse() * camera->get_global_transform()));
        spriteCamera_ = camera->get_global_transform().origin; // #265: the batch's far-to-near order
        // #124: its projection with lengths in the draw space (units per Godot unit along the view's up).
        hostProjection(camera, projection);
        projection = scaledProjection(projection, local.basis.get_column(1).length());
        const godot::Vector3 columns[] = {local.basis.get_column(0).normalized(), local.basis.get_column(1).normalized(),
            -local.basis.get_column(2).normalized(), local.origin};
        for (auto column = 0; column < 4; ++column)
            for (auto row = 0; row < 3; ++row) view[row * 4 + column] = columns[column][row];
    }
    double context[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) context[row * 4 + column] = effectDraw.basis.get_column(column)[row];
        context[row * 4 + 3] = effectDraw.origin[row];
    }
    result = renderable.renderEvaluator->setView(view.data(), projection.data());
    if (result == Result::Ok) result = renderable.renderEvaluator->setContext(context, draw.drawScale);
    if (result != Result::Ok) return result;
    renderable.instancesOnGpu = onGpu;
    if (onGpu)
    {
        // Effect world to the instance's space: through the inverse Draw Matrix into draw space, the sort shift,
        // then the draw basis (the CPU path's instance basis).
        const auto toDraw = godot::Transform3D(godot::Basis(), placement.shift) * evalInverse;
        const auto effectToInstance = godot::Transform3D(placement.instance.basis, godot::Vector3()) * toDraw;
        // #265: a batched draw hands its particle values to the batch (one texture for every member) instead.
        if (!draw.model && !draw.proceduralMaterial.empty() && renderable.spriteMaterial.is_valid() && !batchDrawsCpuSprite(draw, renderable))
            uploadCpuSpriteMaterialValues(draw, renderable, sourceCount, count, extraCount, extraLayout.width, extraLayout.height);
        // #285 stage 2: a model's host mesh axes in effect space (the inverse basis, units included), as the CPU path
        // below takes them: row k holds the k-th effect component of host axes X, Y and Z.
        auto modelRows = std::array<float, 12>{};
        if (draw.model)
        {
            for (auto axis = 0u; axis < 3; ++axis)
            {
                double unit[3]{}, effect[3]{};
                unit[axis] = 1;
                if (convertCoordinates(host.coordinateBasis(), SpatialValueKind::Vector, false, unit, 3, effect) != Result::Ok)
                    return Result::InvalidArgument;
                for (auto component = 0u; component < 3; ++component)
                    modelRows[component * 4 + axis] = static_cast<float>(effect[component]);
            }
        }
        result = updateCpuSpriteOnGpu(host, scope, draw, renderable, sourceCount, view.data(), projection, context,
            effectToInstance, node, draw.model ? &modelRows : nullptr);
        if (result != Result::Ok) return result;
        // #285 stage 1: under a Render Texture target the slot pass draws the GPU-written instances (a slot is not per
        // camera; a limited draw goes into it while any camera's band draws it).
        if (renderable.renderTarget && renderable.gpuSprites)
        {
            const auto quality = host.hostQuality();
            if (draw_order::drawnAnywhere(draw.sort, lodKey(renderable), host.coordinateBasis().unitsPerMetre,
                    renderable.placed.origin,
                    lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier))))
                submitCpuRenderTargetGpu(draw, renderable, node, sourceCount, count, extraCount, extraCount ? extraLayout.width : 0u);
            else
                renderable.renderTarget->clear();
        }
        return Result::Ok;
    }
    renderable.drawsItself();
    // #109: Scalability in the Render Graph follows the player's quality_tier_override (High when not set).
    if (result == Result::Ok) result = renderable.renderEvaluator->setQuality(host.hostQuality());
    if (result == Result::Ok) result = setRenderGraphClock(*renderable.renderEvaluator, host, scope);
    if (result == Result::Ok) result = renderable.renderEvaluator->evaluate(renderable.renderParticles.data(), sourceCount,
        customStride ? renderable.renderCustom.data() : nullptr, customStride, renderable.renderOutputs.data());
    if (result != Result::Ok) return result;
    // #168 the renderer's Sort Mode: the particles (and every per-particle array read below) are put in draw order,
    // keyed by the draw-space positions and the view above; each composition part keeps that order.
    if (draw.sortMode != ParticleSortMode::None && sourceCount > 1)
    {
        renderable.sortKeys.resize(sourceCount);
        renderable.sortOrder.resize(sourceCount);
        const auto settings = ParticleSortSettings{draw.sortMode, draw.sortMethod, draw.sortResolution};
        renderable.sortWork.resize(particleSortWorkWords(settings, sourceCount) + 1);
        result = sortParticles(settings, view.data(), renderable.renderOutputs.data(), stride,
            static_cast<std::size_t>(draw.renderSlots[0]), renderable.renderParticles.data(), sourceCount,
            renderable.sortKeys.data(), renderable.sortWork.data(), renderable.sortOrder.data());
        if (result != Result::Ok) return result;
        const auto permute = [&](std::uint8_t* base, std::size_t rowBytes) {
            renderable.sortScratch.assign(base, base + rowBytes * sourceCount);
            for (auto rank = std::size_t{}; rank < sourceCount; ++rank)
                std::memcpy(base + rank * rowBytes, renderable.sortScratch.data() + renderable.sortOrder[rank] * rowBytes, rowBytes);
        };
        permute(reinterpret_cast<std::uint8_t*>(renderable.renderParticles.data()), sizeof(RenderParticle));
        permute(reinterpret_cast<std::uint8_t*>(renderable.renderOutputs.data()), stride * sizeof(double));
        if (!draw.model && !draw.proceduralMaterial.empty())
        {
            for (auto part = std::size_t{}; part < parts; ++part)
                permute(renderable.particleMaterialBytes.ptrw() + part * sourceCount * sizeof(LiberaParticleMaterialValues),
                    sizeof(LiberaParticleMaterialValues));
            if (extraCount) permute(renderable.particleExtraBytes.ptrw(), extraCount * sizeof(float));
        }
    }
    const auto& slots = draw.renderSlots;
    // A model's host axes in effect space (the inverse basis, units included: the mesh is in host units like an
    // engine mesh, and the instance adds the units back), one row per host axis (#162).
    auto modelBasis = std::array<std::array<double, 3>, 3>{};
    if (draw.model)
    {
        for (auto axis = 0u; axis < 3; ++axis)
        {
            double unit[3]{};
            unit[axis] = 1;
            if (convertCoordinates(host.coordinateBasis(), SpatialValueKind::Vector, false, unit, 3,
                    modelBasis[axis].data()) != Result::Ok)
            {
                return Result::InvalidArgument;
            }
        }
    }
    renderable.mirroredParticles.clear();
    // Model particles: plain placements fill the MultiMesh in order, mirrored ones the mirror's.
    auto plainCount = std::uint32_t{};
    auto mirrorCount = std::uint32_t{};
    for (auto part = std::size_t{}; part < parts; ++part)
    {
        for (auto particleIndex = std::size_t{}; particleIndex < sourceCount; ++particleIndex)
        {
            if (renderable.renderParticles[particleIndex].id == 0)
            {
                return Result::InvalidBinary;
            }
            const auto* row = renderable.renderOutputs.data() + particleIndex * stride;
            // Effect-world outputs back in the instance's draw space: points through the inverse Draw Matrix,
            // axes through its linear part.
            const auto vector = [row, &evalInverse](std::uint32_t slot) {
                return evalInverse.basis.xform(godot::Vector3(row[slot], row[slot + 1], row[slot + 2]));
            };
            const auto point = [row, &evalInverse](std::uint32_t slot) {
                return evalInverse.xform(godot::Vector3(row[slot], row[slot + 1], row[slot + 2]));
            };
            if (draw.model)
            {
                // Lanes 12-15 are the instance custom data (INSTANCE_CUSTOM): the Render Graph color.
                // The effect-world model M (columns: the Render Graph's axes times its scale) times the
                // inverse direction basis, so the host mesh's own axes follow the effect axes.
                const auto scale = godot::Vector3(row[slots[4]], row[slots[4] + 1], row[slots[4] + 2]); // unitless
                const godot::Vector3 effectAxes[] = {vector(slots[1]) * scale.x, vector(slots[2]) * scale.y, vector(slots[3]) * scale.z};
                const auto column = [&](std::size_t host) {
                    return effectAxes[0] * modelBasis[host][0] + effectAxes[1] * modelBasis[host][1] + effectAxes[2] * modelBasis[host][2];
                };
                const auto axisX = column(0), axisY = column(1), axisZ = column(2);
                const auto origin = point(slots[0]) + placement.shift;
                // A mirrored placement goes to the mirrored MultiMesh as kMirror * placement (x row negated).
                const auto mirrored = axisX.dot(axisY.cross(axisZ)) < 0;
                const auto flip = mirrored ? -1.0 : 1.0;
                const auto values = std::array<double, 16>{flip * axisX.x, flip * axisY.x, flip * axisZ.x, flip * origin.x,
                                                           axisX.y, axisY.y, axisZ.y, origin.y,
                                                           axisX.z, axisY.z, axisZ.z, origin.z,
                                                           row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]};
                if (mirrored)
                {
                    const auto reserved = reserveMirror(renderable, node);
                    if (reserved != Result::Ok) return reserved;
                    if (renderable.mirrorInstance.isValid())
                    {
                        godot::RenderingServer::get_singleton()->instance_set_transform(renderable.mirrorInstance.get(), placement.instance * kMirror);
                        const auto quality = host.hostQuality(); // #146/#185 the mirrored batch follows the same LOD
                        draw_order::applyInstance(renderable.mirrorInstance.get(), draw.sort, host.coordinateBasis().unitsPerMetre,
                            &placement.instance.origin,
                            lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
                    }
                }
                if (mirrored && renderable.parameters) renderable.mirroredParticles.push_back(static_cast<std::uint32_t>(particleIndex));
                auto *data = mirrored ? renderable.mirrorBuffer.ptrw() + std::size_t{mirrorCount++} * instanceStride
                    : buffer + std::size_t{plainCount++} * instanceStride;
                for (auto field = std::size_t{}; field < values.size(); ++field)
                {
                    if (!std::isfinite(values[field]) || std::abs(values[field]) > std::numeric_limits<float>::max())
                    {
                        return Result::NonFinite;
                    }
                    data[field] = static_cast<float>(values[field]);
                }
                continue;
            }
            // #162 one rule in every engine: the Draw Matrix moves the particles but does not size the sprites
            // (Draw scale does, through Render Particle Size; a Direct Draw's scale is in its Render Graph's Size). The instance carries the Draw Matrix, so the quad's
            // axes are taken back through its inverse: in the world they are unit length times the size.
            const auto unsized = [&](const godot::Vector3& local) {
                return drawLinearInverse.xform(drawLinear.xform(local).normalized());
            };
            const auto right = unsized(vector(slots[1])), up = unsized(vector(slots[2]));
            const auto sx = row[slots[3]], sy = row[slots[3] + 1];
            auto axisX = right * sx, axisY = up * sy;
            auto origin = point(slots[0]) + placement.shift;
            auto *data = buffer + (part * sourceCount + particleIndex) * instanceStride;
            const auto& particle = renderable.renderParticles[particleIndex];
            auto sprite = ParticleSpriteSample{};
            if (draw.hasSpriteAnimation)
            {
                const auto status = draw.spriteAnimation.sample(part, particle.age, sprite, draw.frameBlend);
                if (status != Result::Ok)
                {
                    return status;
                }
                // The cell's pose (rotation, scale, offset) in the Render Graph's right/up plane.
                const auto c = std::cos(sprite.rotation), s = std::sin(sprite.rotation);
                axisX = right * (c * sx * sprite.scaleX) + up * (s * sx * sprite.scaleX);
                axisY = right * (-s * sy * sprite.scaleY) + up * (c * sy * sprite.scaleY);
                origin += right * (sx * sprite.x) + up * (sy * sprite.y);
            }
            {
                // Channels 4-19: rects, blend / frame position / frame count / phase, then age,
                // normalized age, lifetime and random.
                auto* channels = renderable.channels.data() + (part * sourceCount + particleIndex) * sprites::kLbChannelFloats;
                const auto random = static_cast<float>(particle.random);
                // Without a timeline the rects are the whole texture (0, 0, 1, 1), as in Unreal, Unity and the GPU
                // sprite kernel (#151 2b; the material reads a zero rect the same way).
                const double lanes[sprites::kLbChannelFloats] = {
                    sprite.uv[0], sprite.uv[1], sprite.uv[2], sprite.uv[3],
                    sprite.nextUv[0], sprite.nextUv[1], sprite.nextUv[2], sprite.nextUv[3],
                    sprite.blend, sprite.framePosition, sprite.frameCount, sprite.phase,
                    particle.age, particle.life > 0 ? std::clamp(particle.age / particle.life, 0.0, 1.0) : 0.0,
                    particle.life, random};
                for (auto lane = 0u; lane < sprites::kLbChannelFloats; ++lane)
                    channels[lane] = std::isfinite(lanes[lane]) ? static_cast<float>(lanes[lane]) : 0.0f;
            }
            // #344: in host space, the third axis (the quad's normal) toward the viewer, as right and up appear there.
            const auto& toHost = placement.instance.basis;
            const auto axisZ = toHost.xform(right).cross(toHost.xform(up)).normalized();
            axisX = toHost.xform(axisX);
            axisY = toHost.xform(axisY);
            origin = toHost.xform(origin);
            const auto values = std::array<double, 16>{axisX.x, axisY.x, axisZ.x, origin.x,
                                                       axisX.y, axisY.y, axisZ.y, origin.y,
                                                       axisX.z, axisY.z, axisZ.z, origin.z,
                                                       row[slots[4]], row[slots[4] + 1], row[slots[4] + 2], row[slots[4] + 3]};
            for (auto field = std::size_t{}; field < values.size(); ++field)
            {
                if (!std::isfinite(values[field]) || std::abs(values[field]) > std::numeric_limits<float>::max())
                {
                    return Result::NonFinite;
                }
                data[field] = static_cast<float>(values[field]);
            }
        }
    }
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        return Result::InvalidArgument;
    }
    renderable.activeCount = draw.model ? plainCount : static_cast<std::uint32_t>(count);
    renderable.mirrorCount = mirrorCount;
    if (!draw.model)
    {
        if (!sprites::uploadChannels(renderable.channels.data(), static_cast<std::uint32_t>(count), renderable.channelBytes,
                renderable.channelTexture))
            return Result::InsufficientWork;
        if (renderable.spriteMaterial.is_valid() && !renderable.materialShared)
            renderable.spriteMaterial->set_shader_parameter("libera_sprite_data", renderable.channelTexture);
    }
    if (renderable.parameters) writeMaterialParameters(host.coordinateBasis(), draw, renderable, sourceCount, parts);
    if (!draw.model && !draw.proceduralMaterial.empty())
    {
        uploadCpuSpriteMaterialValues(draw, renderable, sourceCount, count, extraCount, extraLayout.width, extraLayout.height);
        if (renderable.gpuSprites) renderable.spriteMaterial->set_shader_parameter("libera_sorted", false); // #151 2b
    }
    // #146/#185: a slot is not per camera; a limited draw goes into it while any camera's band draws it.
    const auto lodQuality = host.hostQuality();
    if (renderable.renderTarget && !draw_order::drawnAnywhere(draw.sort, lodKey(renderable),
            host.coordinateBasis().unitsPerMetre, renderable.placed.origin,
            lod_views::tierOf(lodQuality.availability == HostQualityAvailability::Known, static_cast<int>(lodQuality.tier))))
        renderable.renderTarget->clear();
    else if (renderable.renderTarget)
        submitCpuRenderTarget(draw, renderable, node, sourceCount, count, extraCount, extraCount ? extraLayout.width : 0u);
    renderable.boundsValid = updateCpuBounds(renderable, renderable.placed);
    if (!renderable.boundsValid) {
        return Result::NonFinite;
    }
    render_detail::setInstances(*server, renderable.multiMesh.get(), renderable.buffer);
    server->multimesh_set_visible_instances(renderable.multiMesh.get(),
        static_cast<std::int32_t>(renderable.activeCount));
    if (renderable.mirrorMultiMesh.isValid())
    {
        if (mirrorCount) render_detail::setInstances(*server, renderable.mirrorMultiMesh.get(), renderable.mirrorBuffer);
        server->multimesh_set_visible_instances(renderable.mirrorMultiMesh.get(), static_cast<std::int32_t>(mirrorCount));
    }
    ++cpuBufferUploads_;
    cpuActiveRecords_ += count;
    cpuRecordsTransferred_ += static_cast<std::uint64_t>(renderable.buffer.size()) / instanceStride;
    cpuBytesTransferred_ += static_cast<std::uint64_t>(renderable.buffer.size()) * sizeof(float);
    return Result::Ok;
}

void PackageRenderRenderer::writeMaterialParameters(const CoordinateBasis& basis, const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
    std::size_t sourceCount, std::size_t parts)
{
    auto& values = *renderable.parameters;
    const auto& layout = *values.layout();
    const auto floats = std::size_t{layout.texels()} * 4;
    const auto stride = static_cast<std::size_t>(draw.renderGraph->stride());
    const auto toHost = EffectToHost{basis};
    renderable.vertexReach = layout.parameters.reach(renderable.renderOutputs.data(), stride, sourceCount) * basis.unitsPerMetre;
    auto instance = std::size_t{};
    if (auto* out = values.begin(static_cast<std::uint32_t>(sourceCount * parts)))
    {
        const auto write = [&](std::size_t particle) {
            auto* row = out + instance * floats;
            if (layout.sprite)
            {
                std::memcpy(row, renderable.channels.data() + instance * sprites::kLbChannelFloats, sprites::kLbChannelFloats * sizeof(float));
                row += sprites::kLbChannelFloats;
            }
            layout.parameters.write(renderable.renderOutputs.data() + particle * stride, row, toHost);
            ++instance;
        };
        // In the order of the instances: a model's plain members, then its mirrored ones.
        const auto& mirrored = renderable.mirroredParticles; // ascending
        for (auto part = std::size_t{}; part < parts; ++part)
            for (auto particle = std::size_t{}, skip = std::size_t{}; particle < sourceCount; ++particle)
                if (skip < mirrored.size() && mirrored[skip] == particle) ++skip;
                else write(particle);
        for (const auto particle : mirrored) write(particle);
        values.upload();
    }
    values.place(renderable.instance.get());
    values.place(renderable.mirrorInstance.get(), renderable.activeCount);
}

void PackageRenderRenderer::uploadCpuSpriteMaterialValues(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
    std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::size_t extraWidth, std::size_t extraHeight)
{
    (void)draw;
    const auto image = godot::Image::create_from_data(procedural::kLbParticleMaterialWidth, static_cast<int>(procedural::particleMaterialRows(count)), false,
        godot::Image::FORMAT_RGBAF, renderable.particleMaterialBytes);
    if (renderable.particleMaterialTexture.is_null())
    {
        renderable.particleMaterialTexture = godot::ImageTexture::create_from_image(image);
    }
    else if (renderable.particleMaterialTexture->get_height() != image->get_height())
    {
        renderable.particleMaterialTexture->set_image(image);
    }
    else
    {
        renderable.particleMaterialTexture->update(image);
    }
    renderable.spriteMaterial->set_shader_parameter("particle_material_values", renderable.particleMaterialTexture);
    renderable.spriteMaterial->set_shader_parameter("particle_source_count", static_cast<int>(sourceCount));
    renderable.spriteMaterial->set_shader_parameter("particle_extra_count", static_cast<int>(extraCount));
    if (extraCount)
    {
        const auto extraImage = godot::Image::create_from_data(static_cast<int>(extraWidth), static_cast<int>(extraHeight), false, godot::Image::FORMAT_RGBAF, renderable.particleExtraBytes);
        if (renderable.particleExtraTexture.is_null()) renderable.particleExtraTexture = godot::ImageTexture::create_from_image(extraImage);
        else if (renderable.particleExtraTexture->get_width() != extraImage->get_width() || renderable.particleExtraTexture->get_height() != extraImage->get_height()) renderable.particleExtraTexture->set_image(extraImage);
        else renderable.particleExtraTexture->update(extraImage);
        renderable.spriteMaterial->set_shader_parameter("particle_extra_values", renderable.particleExtraTexture);
        renderable.spriteMaterial->set_shader_parameter("particle_extra_width", static_cast<int>(extraWidth));
    }
}

// #135: whether a CPU particle draw's render data is built this frame. Its last bounds (the box the engine culls
// with) against the camera frustum; slot draws, and draws with no particles or bounds yet, count as seen.
auto PackageRenderRenderer::cpuDrawOff(const SpawnableHost& host, const CpuParticleDraw& draw,
    const CpuParticleRenderInstance& renderable) const -> bool
{
    if (host.displayHidden()) return true; // #233: an effect the budget hides builds nothing (it keeps simulating)
    // Slot draws (submitted or layered) follow LOD in the slot themselves; a draw not placed yet builds.
    if (renderable.renderTarget || renderable.layer || !renderable.hasPlaced || !renderable.instance.isValid() || !draw.sort.levels.table ||
        draw.sort.levels.entry < 0)
        return false;
    const auto quality = host.hostQuality();
    // The same key and anchor as applyInstance, so the band (and its hysteresis) is the one the layers use.
    return !draw_order::drawnAnywhere(draw.sort, lodKey(renderable),
        host.coordinateBasis().unitsPerMetre, renderable.placed.origin,
        lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
}

auto PackageRenderRenderer::buildCpuDraw(const SpawnableScope& scope, const CpuParticleDraw& draw,
    const CpuParticleRenderInstance& renderable, bool lodOff) -> bool
{
    auto seen = true;
    if (!renderable.renderTarget && !renderable.layer && renderable.hasPlaced && (draw.metaball || renderable.activeCount + renderable.mirrorCount > 0))
        seen = visibility_.sees(renderable.cullBox, renderable.placed);
    const auto* container = scope.kind == SpawnableScopeKind::Instance ? scope.containerId : nullptr;
    const auto kind = draw.metaball ? 3u : draw.model ? 2u : 1u;
    return visibility_.build(visibility::Tracker::key(draw.nodeId.data(), container, scope.instanceId, kind), seen,
        draw.metaball ? "cpuMetaball" : draw.model ? "cpuModel" : "cpuSprite", draw.nodeId.data(), lodOff);
}

} // namespace liberafx::godot_adapter
