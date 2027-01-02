// #131 render targets (docs/design/post-process.md §1.2–§1.4, §2.1): CPU and Direct Draw sprites under a Render
// Texture target never draw into the scene (their instance sits on no visibility layer). Each frame the batch's quads,
// channels and material binding go to the slot registry; the slot pass (LiberaFxGodotRenderTargetPass) draws them.
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderTargetMaterial.h"
#include "LiberaFxGodotGpuCpuSprites.h"

#include <godot_cpp/classes/rendering_server.hpp>

#include <godot_cpp/classes/world3d.hpp>

namespace liberafx::godot_adapter {

void PackageRenderRenderer::submitCpuRenderTarget(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
    godot::Node3D& node, std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::uint32_t extraWidth)
{
    auto& handle = *renderable.renderTarget;
    if (!node.is_inside_tree() || !node.is_visible_in_tree() || count == 0 ||
        renderable.buffer.size() < static_cast<std::int64_t>(count * renderable.instanceStride) ||
        renderable.channels.size() < count * sprites::kLbChannelFloats)
    {
        handle.clear();
        return;
    }
    handle.ensureView(node, draw.sort.view);
    auto sprites = render_targets::Sprites{};
    const auto& placed = renderable.placed;
    sprites.origin = {placed.origin.x, placed.origin.y, placed.origin.z};
    if (const auto world = node.get_world_3d(); world.is_valid()) sprites.scenario = world->get_scenario().get_id();
    sprites.count = static_cast<std::uint32_t>(count);
    sprites.customStride = 4;
    sprites.particlesPerPart = static_cast<std::uint32_t>(sourceCount);
    // The batch rows are in the instance's space (placed): host world rows relative to its origin.
    sprites.instances.resize(count * 16);
    const auto* buffer = renderable.buffer.ptr();
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto* in = buffer + index * renderable.instanceStride;
        auto* out = sprites.instances.data() + index * 16;
        for (auto column = 0; column < 4; ++column)
        {
            const auto local = godot::Vector3(in[column], in[4 + column], in[8 + column]);
            const auto world = placed.basis.xform(local);
            out[column] = static_cast<float>(world.x);
            out[4 + column] = static_cast<float>(world.y);
            out[8 + column] = static_cast<float>(world.z);
        }
        for (auto lane = 0; lane < 4; ++lane) out[12 + lane] = in[12 + lane];
    }
    sprites.custom.assign(renderable.channels.begin(), renderable.channels.begin() + static_cast<std::ptrdiff_t>(count * sprites::kLbChannelFloats));
    if (!draw.proceduralMaterial.empty())
    {
        render_targets::readMaterialBinding(renderable.spriteMaterial, sprites.material);
        sprites.material.time = renderable.localTime; // #300: not in the material
        if (renderable.particleMaterialTexture.is_valid()) sprites.material.values = renderable.particleMaterialTexture->get_rid();
        if (extraCount && renderable.particleExtraTexture.is_valid())
        {
            sprites.material.extra = renderable.particleExtraTexture->get_rid();
            sprites.material.extraCount = static_cast<std::uint32_t>(extraCount);
            sprites.material.extraWidth = extraWidth;
        }
    }
    handle.submit(std::move(sprites));
}

void PackageRenderRenderer::submitCpuRenderTargetGpu(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
    godot::Node3D& node, std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::uint32_t extraWidth)
{
    auto& handle = *renderable.renderTarget;
    auto* server = godot::RenderingServer::get_singleton();
    const auto channels = renderable.gpuSprites->instanceChannels();
    if (!server || !node.is_inside_tree() || !node.is_visible_in_tree() || count == 0 || !channels.is_valid())
    {
        handle.clear();
        return;
    }
    if (!renderable.gpuTargetBuffer.is_valid() || renderable.gpuTargetCapacity != renderable.capacity)
    {
        renderable.gpuTargetBuffer = server->multimesh_get_buffer_rd_rid(renderable.multiMesh.get());
        renderable.gpuTargetCapacity = renderable.capacity;
    }
    if (!renderable.gpuTargetBuffer.is_valid())
    {
        handle.clear();
        return;
    }
    handle.ensureView(node, draw.sort.view);
    auto sprites = render_targets::Sprites{};
    const auto& placed = renderable.placed; // identity basis on the GPU chain: the rows are host rows relative to it
    sprites.origin = {placed.origin.x, placed.origin.y, placed.origin.z};
    if (const auto world = node.get_world_3d(); world.is_valid()) sprites.scenario = world->get_scenario().get_id();
    sprites.gpuInstances = renderable.gpuTargetBuffer;
    sprites.gpuCustom = channels;
    sprites.count = static_cast<std::uint32_t>(count);
    sprites.customStride = 4;
    sprites.particlesPerPart = static_cast<std::uint32_t>(sourceCount); // part-major instances, as the CPU path
    if (!draw.proceduralMaterial.empty())
    {
        render_targets::readMaterialBinding(renderable.spriteMaterial, sprites.material);
        sprites.material.time = renderable.localTime; // #300: not in the material
        if (renderable.particleMaterialTexture.is_valid()) sprites.material.values = renderable.particleMaterialTexture->get_rid();
        if (extraCount && renderable.particleExtraTexture.is_valid())
        {
            sprites.material.extra = renderable.particleExtraTexture->get_rid();
            sprites.material.extraCount = static_cast<std::uint32_t>(extraCount);
            sprites.material.extraWidth = extraWidth;
        }
    }
    handle.submit(std::move(sprites));
}

} // namespace liberafx::godot_adapter
