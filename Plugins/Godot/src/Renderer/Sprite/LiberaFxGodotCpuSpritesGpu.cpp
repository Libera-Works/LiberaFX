// #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer drawn through the GPU sprite chain. The
// particles read for the CPU path are packed by Core and uploaded with the CPU evaluator's view, projection and draw
// context; the GPU Render Graph, sort and sprite-instances kernel write the renderer's MultiMesh buffer and its
// channel texture (Gpu/LiberaFxGodotGpuCpuSprites.h). #285 stage 2: a CPU Model Renderer's draw takes the same chain
// with the model-instances kernel (the MultiMesh route: any material reads the instance transform and INSTANCE_CUSTOM).
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotWorld.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <array>
#include <tuple>
#include <cmath>

namespace liberafx::godot_adapter {

auto PackageRenderRenderer::cpuSpriteOnGpu(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) -> bool
{
    // #285 stage 2: a model with its mesh. A Procedural Model stays on the CPU path: it gets no GPU program.
    const auto drawable = draw.model ? draw.proceduralModel.empty() && renderable.modelMesh.is_valid()
                                     : renderable.drawMaterial.is_valid();
    if (!renderable.gpuSprites || !draw.gpuProgram || draw.metaball || draw.decal || !drawable || !gpu_detail::cpuSpritesOnGpu())
        return false;
    // #285: the slot pass reads a Procedural Material's values by particle index; sorted GPU instances read them by
    // the slot they draw (libera_slots), which the slot pass does not have, so that one case stays on the CPU path.
    if (renderable.renderTarget && !draw.model && !draw.proceduralMaterial.empty() && renderable.gpuSprites->sorted()) return false;
    // Compatibility and headless runs have no RenderingDevice: the CPU path draws.
    auto* server = godot::RenderingServer::get_singleton();
    return server && server->get_rendering_device() != nullptr;
}

auto PackageRenderRenderer::updateCpuSpriteOnGpu(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, std::size_t sourceCount, const double view[16],
    const std::array<double, 4>& projection, const double context[16], const godot::Transform3D& effectToInstance,
    godot::Node3D& node, const std::array<float, 12>* modelRows) -> Result
{
    auto& gpu = *renderable.gpuSprites;
    const auto& program = *draw.gpuProgram;
    const auto parts = gpu.parts();
    const auto count = static_cast<std::uint32_t>(sourceCount);
    auto error = godot::String{};
    if (gpu.reserve(count, error) != Result::Ok)
    {
        // The device refused the buffers: this renderer draws on the CPU path from the next frame on.
        godot::UtilityFunctions::push_warning(draw.model ? "LiberaFX: CPU model stays on the CPU path: "
            : "LiberaFX: CPU sprite stays on the CPU path: ", error);
        renderable.gpuSprites.reset();
        return Result::Ok;
    }
    // #265: a batch member lets go of its last frame first (the batch built from it is already queued), so the frame
    // is free again once the render thread has drawn it: takeFrame reuses it instead of making a new one every frame.
    if (renderable.batchMember) renderable.batchMember->frame.reset();
    auto frame = gpu.takeFrame(); // #257: reused when the render thread is done with it
    frame->count = count;
    frame->particles.resize(static_cast<std::int64_t>(sourceCount * gpu::gpuUploadWords(program.particleLayout) * 4));
    frame->custom.resize(static_cast<std::int64_t>(sourceCount * program.customStride * 4));
    // A Procedural Material sprite's random is its material value standard[3] (part 0's copy), as on the CPU path.
    auto& randoms = renderable.gpuSpriteRandoms; // #257: kept with the renderable, no allocation per frame
    randoms.clear();
    if (!draw.model && !draw.proceduralMaterial.empty())
    {
        const auto* values = reinterpret_cast<const LiberaParticleMaterialValues*>(renderable.particleMaterialBytes.ptr());
        randoms.resize(sourceCount);
        for (auto index = std::size_t{}; index < sourceCount; ++index) randoms[index] = values[index].standard[3];
    }
    const auto customSlots = static_cast<std::size_t>(draw.renderGraph->customSlotCount());
    const auto packed = packCpuSpriteGpuParticles(program, renderable.renderParticles.data(), sourceCount,
        customSlots ? renderable.renderCustom.data() : nullptr, customSlots,
        reinterpret_cast<std::uint32_t*>(frame->particles.ptrw()),
        program.customStride ? reinterpret_cast<float*>(frame->custom.ptrw()) : nullptr, randoms.empty() ? nullptr : randoms.data());
    if (packed != Result::Ok) return packed;
    for (auto index = 0u; index < 16u; ++index)
    {
        frame->renderRows[index] = static_cast<float>(view[index]);
        frame->renderRows[16 + index] = static_cast<float>(context[index]);
    }
    for (auto lane = 0u; lane < 4u; ++lane) frame->projection[lane] = static_cast<float>(projection[lane]);
    frame->sizeScale = static_cast<float>(draw.drawScale);
    const auto quality = host.hostQuality();
    frame->qualityTier = quality.availability == HostQualityAvailability::Known ? static_cast<std::uint32_t>(quality.tier) + 1u : 0u;
    frame->finish = {quality.finish.shaderTime(), quality.finish.shaderProgress()};
    frame->time = 0; // the frame is a reused one
    if (draw.renderGraph->readsTime()) // #368
    {
        auto age = 0.0;
        if (const auto read = host.scopeAge(scope, age); read != Result::Ok) return read;
        frame->time = static_cast<float>(age);
    }
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column)
            frame->instanceRows[row * 4 + column] = static_cast<float>(effectToInstance.basis.rows[row][column]);
        frame->instanceRows[row * 4 + 3] = static_cast<float>(effectToInstance.origin[row]);
    }
    if (modelRows) frame->modelRows = *modelRows;
    if (draw.materialParameters.world()) frame->worldAxes = gpu_detail::worldAxes(host.coordinateBasis());
    // Auto bounds from this frame's CPU positions (cpu-particle-speed.md, "Bounds"): through the Draw Matrix when the
    // Render Graph's Position is drawn (context), then effect world to the instance's space.
    const auto fixed = renderable.bounds.present && renderable.bounds.fixed;
    auto reachEstimate = -1.0;
    using PositionSource = liberafx::draw::CpuSpriteGpuProgram::PositionSource;
    if (!fixed && program.positionSource != PositionSource::None)
    {
        auto toInstance = effectToInstance;
        if (program.positionSource == PositionSource::DrawnParticle)
            toInstance = effectToInstance * godot::Transform3D(context[0], context[1], context[2], context[4], context[5], context[6],
                context[8], context[9], context[10], context[3], context[7], context[11]);
        double rows[12];
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 3; ++column) rows[row * 4 + column] = toInstance.basis.rows[row][column];
            rows[row * 4 + 3] = toInstance.origin[row];
        }
        frame->positions = liberafx::cpuSpriteGpuPositionBox(renderable.renderParticles.data(), sourceCount, rows);
        // One quad per particle sized by its Size: the reach is known on the CPU until the GPU measures it.
        if (parts == 1 && draw.materialParameters.port(liberafx::draw::kLbWorldOffsetChannel) < 0) // #375: unknown with World Offset
        {
            const auto axes = [](const godot::Basis& basis) {
                return std::max({basis.get_column(0).length(), basis.get_column(1).length(), basis.get_column(2).length()});
            };
            reachEstimate = liberafx::cpuSpriteGpuSizeReach(program, renderable.renderParticles.data(), sourceCount, draw.drawScale,
                std::max(axes(effectToInstance.basis), axes(toInstance.basis)));
        }
    }
    // #265: in the shared world's completion the draw joins its world's batch instead of drawing alone.
    // A member alone in its key at the last flush (or new) draws itself and only enrols: a batch of one would cost
    // more than the plain draw (as #274's group of one).
    if (batchDrawsCpuSprite(draw, renderable))
        return submitCpuSpriteBatchMember(host, draw, renderable, sourceCount, effectToInstance, reachEstimate, frame, false);
    if (renderable.batchMember && renderable.batchMember->drawn) gpu.bound.valid = false; // a batch drew it last frame
    if (batchesCpuSprite(draw, renderable))
    {
        const auto enrolled = submitCpuSpriteBatchMember(host, draw, renderable, sourceCount, effectToInstance, reachEstimate,
            frame, true);
        if (enrolled != Result::Ok) return enrolled;
    }
    else renderable.batchMember.reset(); // drawn alone again
    const auto positions = frame->positions;
    // #285 stage 2: a model's mirrored members go to the mirrored MultiMesh (written on the GPU, no CPU array).
    if (draw.model)
    {
        if (const auto reserved = reserveMirror(renderable, node, false); reserved != Result::Ok) return reserved;
        auto* server = godot::RenderingServer::get_singleton();
        server->instance_set_transform(renderable.mirrorInstance.get(), renderable.placed * kMirror);
        const auto quality = host.hostQuality(); // #146/#185 the mirrored batch follows the same LOD
        draw_order::applyInstance(renderable.mirrorInstance.get(), draw.sort, host.coordinateBasis().unitsPerMetre,
            &renderable.placed.origin,
            lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    }
    if (renderable.parameters) // #300
    {
        if (renderable.parameters->reserve(count * parts)) frame->parameterRange = renderable.parameters->range();
        renderable.parameters->place(renderable.instance.get());
        renderable.parameters->place(renderable.mirrorInstance.get()); // the same members
    }
    gpu.submit(renderable.multiMesh.get(), frame, draw.model ? renderable.mirrorMultiMesh.get() : godot::RID{});
    // #257: the parameters only when they change (each set looks the name up); the textures are replaced when the
    // buffers grow.
    static const auto& spriteData = *new godot::StringName("libera_sprite_data"); // never destroyed
    static const auto& slotsName = *new godot::StringName("libera_slots"); // never destroyed
    static const auto& sortedName = *new godot::StringName("libera_sorted"); // never destroyed
    // #285: a material that is not a ShaderMaterial (an Engine Material such as StandardMaterial3D) reads only the
    // MultiMesh instance data; the channel and slot textures are for LIBERA FX's own sprite shaders.
    if (renderable.spriteMaterial.is_valid() && !renderable.materialShared)
    {
        const auto materialRid = renderable.spriteMaterial->get_rid();
        if (gpu.bound.material != materialRid) gpu.bound.valid = false; // another material: give it everything
        gpu.bound.material = materialRid;
        const auto channel = gpu.channelTexture();
        const auto channelRid = channel.is_valid() ? channel->get_rid() : godot::RID{};
        if (!gpu.bound.valid || gpu.bound.channel != channelRid)
            renderable.spriteMaterial->set_shader_parameter(spriteData, channel);
        if (!draw.proceduralMaterial.empty())
        {
            // Sorted, an instance reads its particle's values by the slot it draws (the values are not permuted).
            const auto slots = gpu.slotTexture();
            const auto slotsRid = slots.is_valid() ? slots->get_rid() : godot::RID{};
            if (!gpu.bound.valid || gpu.bound.slots != slotsRid)
                renderable.spriteMaterial->set_shader_parameter(slotsName, slots);
            if (!gpu.bound.valid || gpu.bound.sorted != gpu.sorted())
                renderable.spriteMaterial->set_shader_parameter(sortedName, gpu.sorted());
            gpu.bound.slots = slotsRid;
            gpu.bound.sorted = gpu.sorted();
        }
        gpu.bound.channel = channelRid;
        gpu.bound.valid = true;
    }
    const auto instances = count * parts;
    renderable.activeCount = instances;
    // A model's mirrored instance shows while the mirror pass moves members to it (read back a frame or two late).
    // A mirroring placement (Draw Matrix) mirrors every member at once: shown without waiting for the read. The
    // placement mirrors when effect-to-instance times the host mesh axes does (the coordinate basis may mirror both).
    auto placementMirrors = false;
    if (draw.model && modelRows)
    {
        const auto& m = *modelRows;
        const auto axes = godot::Basis(m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]);
        placementMirrors = effectToInstance.basis.determinant() * axes.determinant() < 0;
    }
    renderable.mirrorCount = draw.model && (gpu.mirrored() || placementMirrors) ? instances : 0;
    // Bounds (bounds.md): the package's Fixed box; else this frame's CPU position box grown by how far the drawn
    // sprites reach past it (measured from a download a frame or two late); else (a Position that is not the particle
    // position, or before the first download) the scene-wide box.
    auto* server = godot::RenderingServer::get_singleton();
    auto measured = godot::AABB{};
    auto box = godot::AABB{};
    auto margin = 0.0;
    const auto measuredValid = !fixed && positions.valid && gpu.reachMargin(reachEstimate, margin);
    if (measuredValid)
    {
        const auto low = godot::Vector3(static_cast<godot::real_t>(positions.min[0] - margin),
            static_cast<godot::real_t>(positions.min[1] - margin), static_cast<godot::real_t>(positions.min[2] - margin));
        const auto high = godot::Vector3(static_cast<godot::real_t>(positions.max[0] + margin),
            static_cast<godot::real_t>(positions.max[1] + margin), static_cast<godot::real_t>(positions.max[2] + margin));
        measured = godot::AABB(low, high - low);
    }
    if (fixed || measuredValid)
    {
        if (!bounds::resolve(renderable.bounds, owner_, renderable.placed, measured, box)) return Result::NonFinite;
    }
    else
    {
        const auto units = coordinates_.unitsPerMetre > 0.0 && std::isfinite(coordinates_.unitsPerMetre) ? coordinates_.unitsPerMetre : 1.0;
        const auto extent = static_cast<godot::real_t>(1.0e5 * units);
        box = godot::AABB(godot::Vector3(-extent, -extent, -extent), godot::Vector3(2 * extent, 2 * extent, 2 * extent));
    }
    server->multimesh_set_custom_aabb(renderable.multiMesh.get(), box);
    renderable.cullBox = box;
    renderable.boundsBasis = renderable.placed.basis;
    renderable.boundsValid = true;
    server->multimesh_set_visible_instances(renderable.multiMesh.get(), static_cast<std::int32_t>(instances));
    if (draw.model)
    {
        // The mirrored instance is placed * kMirror: its box is the plain one mirrored in X.
        const auto mirroredBox = kMirror.xform(box);
        server->multimesh_set_custom_aabb(renderable.mirrorMultiMesh.get(), mirroredBox);
        server->multimesh_set_visible_instances(renderable.mirrorMultiMesh.get(), static_cast<std::int32_t>(renderable.mirrorCount));
        ++cpuModelGpuDraws_;
    }
    else
        ++cpuSpriteGpuDraws_;
    ++cpuBufferUploads_;
    cpuActiveRecords_ += instances;
    cpuRecordsTransferred_ += renderable.capacity;
    cpuBytesTransferred_ += std::uint64_t{renderable.capacity} * renderable.instanceStride * sizeof(float);
    return Result::Ok;
}

auto PackageRenderRenderer::batchesCpuSprite(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) const -> bool
{
    if (!cpu_sprite_batches::collecting() || scopeStacked_) return false;
    if (renderable.fadeKey != 0 && renderable.cameraMask == 0) return false; // a copy per LOD Fade value; one per camera batches (#303)
    if (draw.model) return false; // #285 stage 2: a model's GPU route writes its own MultiMesh (no sprite batch)
    if (draw.sort.levels.table && draw.sort.levels.entry >= 0) return false; // views hide it per effect (#146/#185)
    // Members move by their origin's offset through the Position output: a graph without one draws alone.
    if (!draw.gpuProgram || !draw.gpuProgram->program || draw.gpuProgram->program->slots[0] < 0) return false;
    // A card in a draw stack (#130: another CPU card of its scope in its Sort Group) keeps its own instance: a batch per
    // card would interleave the stacks of overlapping effects.
    if (scopeDraws_)
        for (const auto& other : *scopeDraws_)
            if (&other != &draw && other.sort.group == draw.sort.group && other.sort.framebuffer == draw.sort.framebuffer) return false;
    return true;
}

auto PackageRenderRenderer::batchDrawsCpuSprite(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) const -> bool
{
    return renderable.batchMember && !renderable.batchMember->alone && batchesCpuSprite(draw, renderable);
}

auto PackageRenderRenderer::submitCpuSpriteBatchMember(SpawnableHost& host, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, std::size_t sourceCount, const godot::Transform3D& effectToInstance,
    double reachEstimate, std::shared_ptr<gpu_detail::CpuSpriteGpuFrame> frame, bool alone) -> Result
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!renderable.batchMember) renderable.batchMember = std::make_shared<cpu_sprite_batches::Member>();
    auto& member = *renderable.batchMember;
    member.owner = reinterpret_cast<std::uintptr_t>(this);
    if (root_)
        if (const auto world = worldOf(*root_); world.is_valid()) member.scenario = world->get_scenario();
    member.sprites = renderable.gpuSprites;
    member.material = renderable.spriteMaterial;
    member.sharedMaterial = renderable.materialShared;
    member.anchor = renderable.placed.origin;
    member.basis = effectToInstance.basis;
    for (auto axis = 0; axis < 3; ++axis) member.translation[axis] = effectToInstance.origin[axis];
    member.reachEstimate = reachEstimate;
    member.fixedBox = false;
    if (renderable.bounds.present && renderable.bounds.fixed)
    {
        auto box = godot::AABB{};
        if (!bounds::resolve(renderable.bounds, owner_, renderable.placed, godot::AABB{}, box)) return Result::NonFinite;
        member.fixedBox = true;
        member.box = box;
    }
    member.camera = spriteCamera_;
    member.sort = draw.sort;
    member.cameraMask = renderable.cameraMask;
    member.unitsPerMetre = coordinates_.unitsPerMetre > 0.0 && std::isfinite(coordinates_.unitsPerMetre) ? coordinates_.unitsPerMetre : 1.0;
    const auto quality = host.hostQuality();
    member.tier = lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier));
    member.procedural = !draw.proceduralMaterial.empty();
    member.extraCount = static_cast<std::uint32_t>(draw.materialCustomSlots.size() > 16 ? draw.materialCustomSlots.size() - 16 : 0);
    if (member.procedural && !alone) // a member that draws itself keeps no reference: its renderer writes the array again
    {
        frame->values = renderable.particleMaterialBytes; // shared: the member lets go of its frame before writing again
        member.extras = member.extraCount ? renderable.particleExtraBytes : godot::PackedByteArray{};
    }
    member.frame = std::move(frame);
    member.visible = true;
    member.drew = alone;
    cpu_sprite_batches::submit(renderable.batchMember); // the key is worked out by the flush, only when it has company
    if (alone) return Result::Ok;
    // Its own MultiMesh draws nothing while the batch draws it; the #135 box is the one the batch drew it with.
    const auto parts = renderable.gpuSprites->parts();
    const auto instances = static_cast<std::uint32_t>(sourceCount) * parts;
    server->multimesh_set_visible_instances(renderable.multiMesh.get(), 0);
    renderable.activeCount = instances;
    renderable.mirrorCount = 0;
    if (member.drawnBoxKnown) renderable.cullBox = member.drawnBox;
    else
    {
        const auto extent = static_cast<godot::real_t>(1.0e5 * member.unitsPerMetre);
        renderable.cullBox = godot::AABB(godot::Vector3(-extent, -extent, -extent), godot::Vector3(2 * extent, 2 * extent, 2 * extent));
    }
    renderable.boundsBasis = renderable.placed.basis;
    renderable.boundsValid = true;
    cpuActiveRecords_ += instances; // the batch's draw and uploads count once, under the renderer that holds it
    return Result::Ok;
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto PackageRenderRenderer::testCpuSpriteParity(SpawnableHost& host, godot::Dictionary& out, bool model) -> Result
{
    auto index = std::size_t{};
    while (index < rootCpuRenderables_.size() && !(rootCpuRenderables_[index].gpuSprites &&
            rootCpuParticles_[index].model == model && cpuSpriteOnGpu(rootCpuParticles_[index], rootCpuRenderables_[index])))
        ++index;
    out["eligible"] = index < rootCpuRenderables_.size();
    if (index == rootCpuRenderables_.size() || !root_) return Result::NotReady;
    auto& renderable = rootCpuRenderables_[index];
    const auto previous = gpu_detail::cpuSpritesOnGpu();
    // The same particles twice: the CPU path, then the GPU path.
    gpu_detail::setCpuSpritesOnGpu(false);
    auto result = updateCpuParticles(host, {}, rootCpuParticles_, rootCpuRenderables_, *root_);
    const auto cpuPlaced = renderable.placed;
    // A model's mirrored members are in the mirrored MultiMesh's array, after the plain ones here.
    const auto plain = renderable.activeCount;
    const auto mirrored = model ? renderable.mirrorCount : 0u;
    const auto total = plain + mirrored;
    auto cpu = std::vector<float>(renderable.buffer.ptr(), renderable.buffer.ptr() + std::size_t{plain} * 16);
    if (mirrored)
        cpu.insert(cpu.end(), renderable.mirrorBuffer.ptr(), renderable.mirrorBuffer.ptr() + std::size_t{mirrored} * 16);
    auto cpuChannels = renderable.channels;
    gpu_detail::setCpuSpritesOnGpu(true);
    auto reach = 0.0, reachReference = 0.0;
    // #310: with the downloads of the frames before finished, the GPU draw below measures its own instances.
    if (renderable.gpuSprites) renderable.gpuSprites->readReach({}, reach, reachReference);
    if (result == Result::Ok) result = updateCpuParticles(host, {}, rootCpuParticles_, rootCpuRenderables_, *root_);
    gpu_detail::setCpuSpritesOnGpu(previous);
    if (result != Result::Ok) return result;
    const auto parts = renderable.gpuSprites ? renderable.gpuSprites->parts() : 1u;
    out["cpu_instances"] = static_cast<std::int64_t>(total);
    out["gpu_instances"] = static_cast<std::int64_t>(renderable.activeCount);
    auto gpu = std::vector<float>{}, gpuChannels = std::vector<float>{};
    if (!renderable.gpuSprites || renderable.activeCount != total || total == 0) return Result::NotReady;
    if (!renderable.gpuSprites->readInstances(renderable.multiMesh.get(), total / parts, gpu, gpuChannels))
    {
        out["read"] = false;
        return Result::NotReady;
    }
    auto reachInstances = gpu;
    if (model)
    {
        // Both paths' members as placements relative to the anchor (the instance's basis and kMirror applied), ordered
        // by position: which MultiMesh holds a member can differ (the CPU splits by its draw-space determinant, the GPU
        // by the placed one), the placement cannot. The GPU writes every member at its slot in both MultiMeshes.
        auto gpuMirror = std::vector<float>{}, unused = std::vector<float>{};
        if (!renderable.mirrorMultiMesh.isValid() ||
            !renderable.gpuSprites->readInstances(renderable.mirrorMultiMesh.get(), total, gpuMirror, unused))
        {
            out["read"] = false;
            return Result::NotReady;
        }
        const auto shown = [](const float* m) { return std::any_of(m, m + 12, [](float value) { return value != 0.0f; }); };
        // #310: the reach counts the mirrored members too, where they are drawn (kMirror: row 0 negated).
        auto gpuMirrored = std::int64_t{};
        for (auto member = std::size_t{}; member < total; ++member)
            if (const auto* m = gpuMirror.data() + member * 16; shown(m))
            {
                auto* plainRows = reachInstances.data() + member * 16;
                std::copy(m, m + 16, plainRows);
                for (auto lane = 0; lane < 4; ++lane) plainRows[lane] = -plainRows[lane];
                ++gpuMirrored;
            }
        out["gpu_mirrored"] = gpuMirrored;
        using Member = std::array<float, 16>;
        // basis * (mirror ? kMirror : I) * m, colour kept.
        const auto place = [](const float* m, const godot::Basis& basis, bool mirror) {
            auto rows = godot::Basis(m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]);
            auto origin = godot::Vector3(m[3], m[7], m[11]);
            if (mirror)
            {
                rows = kMirror.basis * rows;
                origin = kMirror.basis.xform(origin);
            }
            rows = basis * rows;
            origin = basis.xform(origin);
            auto out = Member{};
            for (auto row = 0; row < 3; ++row)
            {
                for (auto column = 0; column < 3; ++column) out[row * 4 + column] = static_cast<float>(rows.rows[row][column]);
                out[row * 4 + 3] = static_cast<float>(origin[row]);
            }
            for (auto lane = 12; lane < 16; ++lane) out[lane] = m[lane];
            return out;
        };
        auto cpuMembers = std::vector<Member>{}, gpuMembers = std::vector<Member>{};
        for (auto member = 0u; member < total; ++member)
            cpuMembers.push_back(place(cpu.data() + std::size_t{member} * 16, cpuPlaced.basis, member >= plain));
        for (auto member = 0u; member < total; ++member)
        {
            if (shown(gpu.data() + std::size_t{member} * 16)) gpuMembers.push_back(place(gpu.data() + std::size_t{member} * 16, {}, false));
            if (shown(gpuMirror.data() + std::size_t{member} * 16))
                gpuMembers.push_back(place(gpuMirror.data() + std::size_t{member} * 16, {}, true));
        }
        out["cpu_mirrored"] = static_cast<std::int64_t>(mirrored);
        if (gpuMembers.size() != cpuMembers.size()) return Result::NotReady;
        const auto byOrigin = [](const Member& a, const Member& b) {
            return std::tie(a[3], a[7], a[11]) < std::tie(b[3], b[7], b[11]);
        };
        std::sort(cpuMembers.begin(), cpuMembers.end(), byOrigin);
        std::sort(gpuMembers.begin(), gpuMembers.end(), byOrigin);
        cpu.clear();
        gpu.clear();
        for (const auto& member : cpuMembers) cpu.insert(cpu.end(), member.begin(), member.end());
        for (const auto& member : gpuMembers) gpu.insert(gpu.end(), member.begin(), member.end());
    }
    out["reach_measured"] = renderable.gpuSprites->readReach(reachInstances, reach, reachReference);
    out["reach"] = reach;
    out["reach_reference"] = reachReference;
    // The CPU quads in the GPU instance's space (both sit at the anchor; the CPU instance adds the draw basis).
    // (A model's members are already placements relative to the anchor, above.)
    const auto basis = model ? godot::Basis{} : cpuPlaced.basis;
    auto worst = 0.0;
    auto failures = 0;
    auto first = godot::String{};
    const auto compare = [&](std::uint32_t instance, const char* what, double expected, double actual) {
        const auto difference = std::abs(expected - actual) / std::max(1.0, std::abs(expected));
        worst = std::max(worst, difference);
        if (difference <= 2e-4) return;
        if (failures++ == 0)
            first = godot::vformat("instance %d %s: CPU %f, GPU %f", static_cast<int>(instance), what, expected, actual);
    };
    for (auto instance = 0u; instance < total; ++instance)
    {
        const auto* c = cpu.data() + std::size_t{instance} * 16;
        const auto* g = gpu.data() + std::size_t{instance} * 16;
        const auto column = [&](const float* m, int axis) { return godot::Vector3(m[axis], m[4 + axis], m[8 + axis]); };
        const godot::Vector3 cpuAxes[] = {basis.xform(column(c, 0)), basis.xform(column(c, 1)), basis.xform(column(c, 2)),
            basis.xform(column(c, 3))};
        // #285 stage 2: a model's three axes and origin are its Transform3D as they are.
        for (auto axis = 0; axis < 4; ++axis)
            for (auto lane = 0; lane < 3 && (model || axis != 2); ++lane)
                compare(instance, axis == 3 ? "origin" : axis == 0 ? "x axis" : axis == 1 ? "y axis" : "z axis",
                    cpuAxes[axis][lane], column(g, axis)[lane]);
        for (auto lane = 12; lane < 16; ++lane) compare(instance, "color", c[lane], g[lane]);
        if (model) continue;
        // The normal by direction: its length follows the basis on one path and is unit on the other.
        const auto normalCpu = cpuAxes[2].normalized(), normalGpu = column(g, 2).normalized();
        if (cpuAxes[2].length() > 0 || column(g, 2).length() > 0) compare(instance, "normal", 1.0, normalCpu.dot(normalGpu));
        for (auto lane = 0; lane < 16; ++lane)
            compare(instance, "channel", cpuChannels[std::size_t{instance} * 16 + lane], gpuChannels[std::size_t{instance} * 16 + lane]);
    }
    out["instances"] = static_cast<std::int64_t>(total);
    out["worst"] = worst;
    out["failures"] = failures;
    out["first_failure"] = first;
    return Result::Ok;
}
#endif

} // namespace liberafx::godot_adapter
