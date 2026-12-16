// #250 fixed-step render interpolation of GPU particles in Godot (docs/design/time-determinism.md, "Fixed step"). An
// emitter of a fixed-step package (EmitterConfig::renderBlend) draws drawnParticles: the particles copied just before
// the last step of an advance (previousParticles) mixed with the last step by the clock's alpha (shader SDK
// gpu-particle-blend), or a copy of the last step while the host does not interpolate. The simulation, topologies,
// Fields and Point Sets read particles.
#pragma once
#include "LiberaFxGodotGpuInternal.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuBlendPipeline {
    godot::RID shader, pipeline;
    auto ready() const -> bool { return pipeline.is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
    void release(godot::RenderingDevice& device);
};

// Render thread, just before the emitter's last step of an advance: the particles become the previous step.
auto captureRenderPrevious(godot::RenderingDevice& device, Emitter& emitter) -> bool;
// Render thread, before the draw-side kernels: drawnParticles = the mix by blend (0 to < 1, with a previous step), else
// a copy of the particles. Nothing for an emitter without drawnParticles.
auto recordRenderBlend(godot::RenderingDevice& device, const GpuBlendPipeline& pipeline, Emitter& emitter, double blend) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
