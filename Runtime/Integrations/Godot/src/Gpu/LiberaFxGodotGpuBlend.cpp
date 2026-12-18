// #250 fixed-step render interpolation of GPU particles in Godot. See LiberaFxGodotGpuBlend.h.
#include "LiberaFxGodotGpuBlend.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaGpuParticleBlend.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto GpuBlendPipeline::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    return liberafx::godot_adapter::sharedCompute(device, liberafx::gpu::shaders::kLbGpuParticleBlend, "LiberaFX GPU particle blend", shader, pipeline, error)
        ? Result::Ok : Result::NotReady;
}

auto captureRenderPrevious(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.previousParticles.is_valid() || !resources.particles.is_valid()) return true;
    // #278: a pooled system's slot.
    if (device.buffer_copy(resources.particles, resources.previousParticles, resources.particleBase * kLbParticleStride, 0,
            emitter.capacity * kLbParticleStride) != OK)
        return false;
    resources.previousValid = true;
    return true;
}

auto recordRenderBlend(RenderingDevice& device, const GpuBlendPipeline& pipeline, Emitter& emitter, double blend) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.drawnParticles.is_valid() || !resources.particles.is_valid()) return true;
    const auto bytes = emitter.capacity * kLbParticleStride;
    // #278: a pooled system's custom data beside the drawn particles, so the draws read both from 0.
    if (resources.drawnCustom.is_valid())
    {
        const auto customBytes = emitter.capacity * emitter.customFloatStride * 4u;
        if (customBytes > 0 && device.buffer_copy(resources.customStorage, resources.drawnCustom,
                resources.particleBase * emitter.customFloatStride * 4u, 0, customBytes) != OK)
            return false;
    }
    if (!(blend >= 0 && blend < 1) || !resources.previousValid || !pipeline.ready())
        return device.buffer_copy(resources.particles, resources.drawnParticles, resources.particleBase * kLbParticleStride, 0,
            bytes) == OK;
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(gpu_runtime_detail::storageUniform(0, resources.particles));
    bindings.append(gpu_runtime_detail::storageUniform(1, resources.previousParticles));
    bindings.append(gpu_runtime_detail::storageUniform(2, resources.drawnParticles));
    const auto uniforms = device.uniform_set_create(bindings, pipeline.shader, 0);
    if (!uniforms.is_valid()) return false;
    auto push = PackedByteArray{};
    push.resize(12); // Capacity, Alpha, ParticleBase (#278; the reflected std430 size)
    const auto capacity = emitter.capacity;
    const auto alpha = static_cast<float>(blend);
    std::memcpy(push.ptrw(), &capacity, 4);
    std::memcpy(push.ptrw() + 4, &alpha, 4);
    std::memcpy(push.ptrw() + 8, &resources.particleBase, 4);
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        device.free_rid(uniforms);
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline.pipeline);
    device.compute_list_bind_uniform_set(list, uniforms, 0);
    device.compute_list_set_push_constant(list, push, 12);
    device.compute_list_dispatch(list, (capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    device.free_rid(uniforms);
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
