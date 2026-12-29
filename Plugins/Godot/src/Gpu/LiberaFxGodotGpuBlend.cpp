// #250 fixed-step render interpolation of GPU particles in Godot. See LiberaFxGodotGpuBlend.h.
#include "LiberaFxGodotGpuBlend.h"
#include "LiberaFxGodotGpuDetail.h"

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto captureRenderPrevious(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.previousParticles.is_valid() || !resources.particles.is_valid()) return true;
    // #278: a pooled system's slot.
    if (device.buffer_copy(resources.particles, resources.previousParticles, resources.particleBase * emitter.particleStride(), 0,
            emitter.capacity * emitter.particleStride()) != OK)
        return false;
    resources.previousValid = true;
    return true;
}

auto recordRenderBlend(RenderingDevice& device, const GpuWorkPrograms& programs, Emitter& emitter, double blend) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.drawnParticles.is_valid() || !resources.particles.is_valid()) return true;
    const auto bytes = emitter.capacity * emitter.particleStride();
    // #278: a pooled system's custom data beside the drawn particles, so the draws read both from 0.
    if (resources.drawnCustom.is_valid())
    {
        const auto customBytes = emitter.capacity * emitter.customFloatStride * 4u;
        if (customBytes > 0 && device.buffer_copy(resources.customStorage, resources.drawnCustom,
                resources.particleBase * emitter.customFloatStride * 4u, 0, customBytes) != OK)
            return false;
    }
    if (!(blend >= 0 && blend < 1) || !resources.previousValid || !programs.ready())
        return device.buffer_copy(resources.particles, resources.drawnParticles, resources.particleBase * emitter.particleStride(), 0,
            bytes) == OK;
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    auto input = gpu_work::ParticleBlendInput{};
    input.capacity = emitter.capacity;
    input.particleLayout = emitter.particleLayout;
    input.particleBase = resources.particleBase; // #278
    input.alpha = static_cast<float>(blend);
    gpu_work::addParticleBlend(builder, input, 0, 1, 2);
    const RID given[]{resources.particles, resources.previousParticles, resources.drawnParticles};
    auto unused = RID{};
    return recordGpuWork(device, programs, builder.view(), given, 3, resources.graphWork, gpu_work::kLbUnbound, unused);
}

} // namespace liberafx::godot_adapter::gpu_detail
