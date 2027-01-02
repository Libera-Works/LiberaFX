// The objects of Godot's RenderingDevice that several passes make in the same way (#574, G6): shaders with their errors, pipelines, samplers,
// textures and uniforms. Whatever a call does not name has Godot's own default: 2D, one layer, one mip level, one sample, no depth test.
#pragma once

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cstdint>

namespace liberafx::godot_adapter::raster {

using Device = godot::RenderingDevice;

// The global device; null in the Compatibility renderer and without a RenderingServer.
auto device() -> Device*;

// Frees what is valid; the RID is empty afterwards.
void freeRid(Device& device, godot::RID& rid);

// The shader of a vertex and a fragment source, by way of the shader cache. Empty: error says why.
auto shader(Device& device, const godot::String& vertex, const godot::String& fragment, const godot::String& name, godot::String& error) -> godot::RID;

struct PipelineOptions final {
    Device::PolygonCullMode cull = Device::POLYGON_CULL_DISABLED;
    Device::TextureSamples samples = Device::TEXTURE_SAMPLES_1;
    bool everySample = false;   // the fragment stage runs for each sample
    bool depthGreater = false;  // tests against the depth of the target, reversed, and writes it
};
// Triangles without vertex buffers.
auto pipeline(Device& device, const godot::RID& shader, std::int64_t framebufferFormat, const godot::Ref<godot::RDPipelineColorBlendState>& blend,
    const PipelineOptions& options = {}) -> godot::RID;
// The state of a target with one colour attachment, or, with null, one that writes every channel without blending.
auto blendState(godot::Ref<godot::RDPipelineColorBlendStateAttachment> attachment = {}) -> godot::Ref<godot::RDPipelineColorBlendState>;

// Nearest or linear, clamped to the edge or repeated in u and v; w is always clamped.
auto sampler(Device& device, bool linear, bool repeat = false) -> godot::RID;

struct Extent final {
    std::int64_t width = 1, height = 1;
    std::int64_t depth = 0; // more than 0: a 3D texture
};
// usage: Device::TEXTURE_USAGE_*. data: the texels, or none.
auto texture(Device& device, Device::DataFormat format, std::int64_t usage, const Extent& extent = {}, const godot::PackedByteArray& data = {}) -> godot::RID;

// b: the texture of a sampler (a) with its texture.
auto uniform(Device::UniformType type, std::int32_t binding, const godot::RID& a, const godot::RID& b = {}) -> godot::Ref<godot::RDUniform>;

// #617: every uniform set of LIBERA FX is made here. On Direct3D 12 a project has room for a fixed number of descriptors; the first set that
// is not made names the project setting for it. Empty: the draw or the step that needs it does not happen.
auto uniformSet(Device& device, const godot::TypedArray<godot::RDUniform>& uniforms, const godot::RID& shader) -> godot::RID;
// Since the process began. Render thread, as the sets.
struct UniformSets final { std::uint64_t made = 0, refused = 0; };
auto uniformSets() -> UniformSets;

} // namespace liberafx::godot_adapter::raster
