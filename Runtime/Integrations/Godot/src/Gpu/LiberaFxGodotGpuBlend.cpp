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
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbGpuParticleBlend);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(device, source);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
        return fail(error, String("Godot could not compile the GPU particle blend") + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    shader = device.shader_create_from_spirv(spirv, "LiberaFX GPU particle blend");
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, "Godot could not create the GPU particle blend", Result::NotReady);
}

void GpuBlendPipeline::release(RenderingDevice& device)
{
    if (pipeline.is_valid()) device.free_rid(pipeline);
    if (shader.is_valid()) device.free_rid(shader);
    pipeline = shader = RID{};
}

auto captureRenderPrevious(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.previousParticles.is_valid() || !resources.particles.is_valid()) return true;
    if (device.buffer_copy(resources.particles, resources.previousParticles, 0, 0, emitter.capacity * kLbParticleStride) != OK)
        return false;
    resources.previousValid = true;
    return true;
}

auto recordRenderBlend(RenderingDevice& device, const GpuBlendPipeline& pipeline, Emitter& emitter, double blend) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.drawnParticles.is_valid() || !resources.particles.is_valid()) return true;
    const auto bytes = emitter.capacity * kLbParticleStride;
    if (!(blend >= 0 && blend < 1) || !resources.previousValid || !pipeline.ready())
        return device.buffer_copy(resources.particles, resources.drawnParticles, 0, 0, bytes) == OK;
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(gpu_runtime_detail::storageUniform(0, resources.particles));
    bindings.append(gpu_runtime_detail::storageUniform(1, resources.previousParticles));
    bindings.append(gpu_runtime_detail::storageUniform(2, resources.drawnParticles));
    const auto uniforms = device.uniform_set_create(bindings, pipeline.shader, 0);
    if (!uniforms.is_valid()) return false;
    auto push = PackedByteArray{};
    push.resize(8); // Capacity, Alpha (the reflected std430 size)
    const auto capacity = emitter.capacity;
    const auto alpha = static_cast<float>(blend);
    std::memcpy(push.ptrw(), &capacity, 4);
    std::memcpy(push.ptrw() + 4, &alpha, 4);
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        device.free_rid(uniforms);
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline.pipeline);
    device.compute_list_bind_uniform_set(list, uniforms, 0);
    device.compute_list_set_push_constant(list, push, 8);
    device.compute_list_dispatch(list, (capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    device.free_rid(uniforms);
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
