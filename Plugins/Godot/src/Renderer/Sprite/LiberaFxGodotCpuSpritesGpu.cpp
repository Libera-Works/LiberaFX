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
    // #265: a batch member lets go of its last frame first (the batch built from it is already queued), so the frame
    // is free again once the render thread has drawn it: takeFrame reuses it instead of making a new one every frame.
    if (renderable.batchMember) renderable.batchMember->frame.reset();
    auto frame = gpu.takeFrame(); // #257: reused when the render thread is done with it
    frame->count = count;
    frame->particles.resize(static_cast<std::int64_t>(sourceCount * gpu::gpuParticleBytes(program.particleLayout)));
    const auto customSlots = static_cast<std::size_t>(draw.renderGraph->customSlotCount());
    const auto packed = packCpuSpriteGpuParticles(program, renderable.renderParticles.data(), sourceCount,
        customSlots ? renderable.renderCustom.data() : nullptr, customSlots,
        reinterpret_cast<std::uint32_t*>(frame->particles.ptrw()));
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
    frame->clock = {};
    if (draw.renderGraph->readsTime()) // #368
    {
        auto clock = ScopeClock{};
        if (const auto read = host.scopeClock(scope, clock); read != Result::Ok) return read;
        frame->time = static_cast<float>(clock.age);
        clock.shared(frame->clock.data());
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
    // A member without another one in its key draws itself and only enrols: a batch of one would cost
    // more than the plain draw (as #274's group of one).
    if (batchDrawsCpuSprite(draw, renderable))
        return submitCpuSpriteBatchMember(host, draw, renderable, sourceCount, effectToInstance, reachEstimate, frame, false);
    // #617: the chain's buffers and uniform sets only now, for a draw that draws itself.
    auto error = godot::String{};
    if (gpu.refused() || gpu.reserve(count, error) != Result::Ok)
    {
        // The device refused them: this renderer draws on the CPU path from the next frame on. For a uniform set the reason has been said.
        if (!error.is_empty())
            godot::UtilityFunctions::push_warning(draw.model ? "LiberaFX: CPU model stays on the CPU path: "
                : "LiberaFX: CPU sprite stays on the CPU path: ", error);
        renderable.batchMember.reset();
        renderable.gpuSprites.reset();
        return Result::Ok;
    }
    renderable.drawsItself();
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
    // On top of Core's answer: models have no batches here yet (draw-batching.md §6), and the copy of a LOD Fade value that several
    // cameras share is alone; one per camera batches (#303). A batch has a copy of a ShaderMaterial: a sprite with another Engine
    // Material (StandardMaterial3D) draws itself.
    return draw.mayShareBatch && !draw.model && renderable.spriteMaterial.is_valid() && cpu_sprite_batches::collecting() &&
        (renderable.fadeKey == 0 || renderable.cameraMask != 0);
}

auto PackageRenderRenderer::batchDrawsCpuSprite(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) const -> bool
{
    if (!batchesCpuSprite(draw, renderable)) return false;
    if (!renderable.batchMember)
    {
        renderable.batchMember = std::make_shared<cpu_sprite_batches::Member>();
        describeBatchMember(draw, renderable);
        cpu_sprite_batches::begins(*renderable.batchMember);
    }
    return !renderable.batchMember->alone;
}

void PackageRenderRenderer::describeBatchMember(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) const
{
    auto& member = *renderable.batchMember;
    if (root_)
        if (const auto world = worldOf(*root_); world.is_valid()) member.scenario = world->get_scenario();
    member.sprites = renderable.gpuSprites;
    member.material = renderable.spriteMaterial;
    member.sort = draw.sort;
}

auto PackageRenderRenderer::submitCpuSpriteBatchMember(SpawnableHost& host, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, std::size_t sourceCount, const godot::Transform3D& effectToInstance,
    double reachEstimate, std::shared_ptr<gpu_detail::CpuSpriteGpuFrame> frame, bool alone) -> Result
{
    auto* server = godot::RenderingServer::get_singleton();
    describeBatchMember(draw, renderable);
    auto& member = *renderable.batchMember;
    member.owner = reinterpret_cast<std::uintptr_t>(this);
    member.sharedMaterial = renderable.materialShared;
    member.anchor = renderable.placed.origin;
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

} // namespace liberafx::godot_adapter
