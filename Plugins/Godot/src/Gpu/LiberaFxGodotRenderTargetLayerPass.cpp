// Render target layers in Godot (#132): depth and colour hand-over between the main view and its layer views, and the
// layer composite into a slot. See LiberaFxGodotRenderTargetLayerPass.h.
#include "LiberaFxGodotRenderTargetLayerPass.h"
#include "LiberaFxGodotColourTarget.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotRenderTargetPass.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter::render_targets {

namespace {
using namespace godot;

// A full-view triangle.
constexpr auto fullViewVertex = R"(#version 450
void main()
{
    vec2 corner = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

// The layer covers the whole view: a texel the layer did not touch (all zero) leaves the slot as it is, so Max and
// Multiply do not see the layer's empty background.
constexpr auto compositeFragment = R"(#version 450
layout(set = 0, binding = 0) uniform sampler2D layer_texture;
layout(push_constant, std430) uniform Params { vec4 inverse_size; } params;
layout(location = 0) out vec4 frag_color;
void main()
{
    vec4 value = textureLod(layer_texture, gl_FragCoord.xy * params.inverse_size.xy, 0.0);
    if (all(equal(value, vec4(0.0)))) discard;
    frag_color = value;
}
)";

// The main view's depth into the layer's depth buffer; the pipeline keeps the nearer value (reversed z: greater).
constexpr auto depthFragment = R"(#version 450
layout(set = 0, binding = 0) uniform sampler2D scene_depth;
layout(push_constant, std430) uniform Params { vec4 inverse_size; } params;
void main()
{
    gl_FragDepth = textureLod(scene_depth, gl_FragCoord.xy * params.inverse_size.xy, 0.0).r;
}
)";

auto copyCompute(bool depth) -> String
{
    return String("#version 450\nlayout(local_size_x = 8, local_size_y = 8) in;\n"
        "layout(set = 0, binding = 0) uniform sampler2D source_texture;\n"
        "layout(set = 0, binding = 1, ") + (depth ? "r32f" : "rgba16f") + R"() uniform restrict writeonly image2D target_image;
layout(push_constant, std430) uniform Params { vec4 scale; } params;
void main()
{
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(texel, imageSize(target_image)))) return;
    vec4 value = texelFetch(source_texture, texel, 0);
    imageStore(target_image, texel, )" + (depth ? "vec4(value.r)" : "value * params.scale") + ");\n}\n";
}

auto uniform(RenderingDevice::UniformType type, int binding, const RID& a, const RID& b = RID{}) -> Ref<RDUniform>
{
    auto value = Ref<RDUniform>{};
    value.instantiate();
    value->set_uniform_type(type);
    value->set_binding(binding);
    value->add_id(a);
    if (b.is_valid()) value->add_id(b);
    return value;
}

void freeRid(RenderingDevice& rd, RID& rid)
{
    if (rid.is_valid()) rd.free_rid(rid);
    rid = RID{};
}

auto device() -> RenderingDevice*
{
    auto* server = RenderingServer::get_singleton();
    return server ? server->get_rendering_device() : nullptr;
}

auto compileRaster(RenderingDevice& rd, const char* fragment, const char* name) -> RID
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX, fullViewVertex);
    source->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT, fragment);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(rd, source);
    for (const auto stage : {RenderingDevice::SHADER_STAGE_VERTEX, RenderingDevice::SHADER_STAGE_FRAGMENT})
    {
        const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(stage);
        if (!message.is_empty())
        {
            UtilityFunctions::push_error("LiberaFX render target layer shader: ", message);
            return RID{};
        }
    }
    return rd.shader_create_from_spirv(spirv, name);
}

auto compileCompute(RenderingDevice& rd, bool depth) -> RID
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, copyCompute(depth));
    const auto spirv = liberafx::godot_adapter::cachedSpirv(rd, source);
    const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
    if (!message.is_empty())
    {
        UtilityFunctions::push_error("LiberaFX render target layer copy shader: ", message);
        return RID{};
    }
    return rd.shader_create_from_spirv(spirv, depth ? "LiberaFX Layer Depth Copy" : "LiberaFX Layer Colour Copy");
}

auto nearestSampler(RenderingDevice& rd) -> RID
{
    auto state = Ref<RDSamplerState>{};
    state.instantiate();
    state->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    state->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    return rd.sampler_create(state);
}

// A storage + sampled texture of `format`, reallocated when the size changes.
auto ensureTexture(RenderingDevice& rd, RID& texture, Vector2i& current, Vector2i size, RenderingDevice::DataFormat format) -> bool
{
    if (texture.is_valid() && current == size) return true;
    freeRid(rd, texture);
    auto textureFormat = Ref<RDTextureFormat>{};
    textureFormat.instantiate();
    textureFormat->set_format(format);
    textureFormat->set_width(size.x);
    textureFormat->set_height(size.y);
    textureFormat->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    texture = rd.texture_create(textureFormat, view);
    current = texture.is_valid() ? size : Vector2i{};
    return texture.is_valid();
}

void dispatchCopy(RenderingDevice& rd, const RID& shader, const RID& pipeline, const RID& sampler, const RID& from, const RID& to,
    Vector2i size, float light = 1.0f)
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler, from));
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_IMAGE, 1, to));
    const auto set = rd.uniform_set_create(bindings, shader, 0);
    if (!set.is_valid()) return;
    const auto list = rd.compute_list_begin();
    rd.compute_list_bind_compute_pipeline(list, pipeline);
    rd.compute_list_bind_uniform_set(list, set, 0);
    // `light`: what the source stores for 1.0 of light (LiberaFxGodotColourTarget.h); alpha is stored whole.
    const float scale[4] = {1.0f / light, 1.0f / light, 1.0f / light, 1.0f};
    auto push = PackedByteArray{};
    push.resize(16);
    std::memcpy(push.ptrw(), scale, 16);
    rd.compute_list_set_push_constant(list, push, 16);
    rd.compute_list_dispatch(list, std::uint32_t((size.x + 7) / 8), std::uint32_t((size.y + 7) / 8), 1);
    rd.compute_list_end();
    rd.free_rid(set);
}

auto inverseSize(Vector2i size) -> PackedByteArray
{
    auto bytes = PackedByteArray{};
    bytes.resize(16);
    const float values[4] = {1.0f / float(std::max(size.x, 1)), 1.0f / float(std::max(size.y, 1)), 0.0f, 0.0f};
    std::memcpy(bytes.ptrw(), values, 16);
    return bytes;
}

// Textures handed from one view to another (render thread; the mutex guards the lists against the main thread's
// destructors).
struct Published final {
    std::uint64_t camera = 0;
    Transform3D transform;
    RID texture;
    Vector2i size;
    std::string slot; // empty: a scene depth
};

struct Registry final {
    std::mutex mutex;
    std::vector<Published> items;
};

auto registry() -> Registry&
{
    static Registry value;
    return value;
}

void publish(Published item)
{
    auto& value = registry();
    std::lock_guard<std::mutex> lock(value.mutex);
    for (auto& existing : value.items)
        if (existing.texture == item.texture)
        {
            existing = std::move(item);
            return;
        }
    value.items.push_back(std::move(item));
}

void withdraw(const RID& texture)
{
    if (!texture.is_valid()) return;
    auto& value = registry();
    std::lock_guard<std::mutex> lock(value.mutex);
    value.items.erase(std::remove_if(value.items.begin(), value.items.end(), [&](const auto& item) { return item.texture == texture; }),
        value.items.end());
}

auto distance(const Transform3D& a, const Transform3D& b) -> double
{
    auto sum = double(a.origin.distance_to(b.origin));
    for (auto column = 0; column < 3; ++column) sum += double(a.basis.get_column(column).distance_to(b.basis.get_column(column)));
    return sum;
}

// The texture published for this camera (exact id), else the one with the nearest camera transform.
auto lookup(std::uint64_t camera, const Transform3D& transform, const std::string& slot, Vector2i& size) -> RID
{
    auto& value = registry();
    std::lock_guard<std::mutex> lock(value.mutex);
    const Published* best = nullptr;
    auto bestDistance = std::numeric_limits<double>::max();
    for (const auto& item : value.items)
    {
        if (item.slot != slot) continue;
        if (camera != 0 && item.camera == camera)
        {
            best = &item;
            break;
        }
        if (camera != 0 && item.camera != 0) continue;
        const auto d = distance(item.transform, transform);
        if (d < bestDistance)
        {
            bestDistance = d;
            best = &item;
        }
    }
    if (!best) return RID{};
    size = best->size;
    return best->texture;
}

} // namespace

auto layerTexture(std::uint64_t camera, const Transform3D& transform, const std::string& slot, Vector2i& size) -> RID
{
    return slot.empty() ? RID{} : lookup(camera, transform, slot, size);
}

LayerComposite::~LayerComposite()
{
    withdraw(depth_);
    auto* rd = device();
    if (!rd) return;
    for (auto& [key, rid] : pipelines_) freeRid(*rd, rid);
    for (auto* rid : {&copyPipeline_, &copyShader_, &compositeShader_, &sampler_, &depth_}) freeRid(*rd, *rid);
}

auto LayerComposite::ensure(RenderingDevice& rd) -> bool
{
    if (compositeShader_.is_valid()) return true;
    if (failed_) return false;
    compositeShader_ = compileRaster(rd, compositeFragment, "LiberaFX Layer Composite");
    copyShader_ = compileCompute(rd, true);
    copyPipeline_ = copyShader_.is_valid() ? rd.compute_pipeline_create(copyShader_) : RID{};
    sampler_ = nearestSampler(rd);
    failed_ = !compositeShader_.is_valid() || !copyPipeline_.is_valid() || !sampler_.is_valid();
    return !failed_;
}

void LayerComposite::publishDepth(RenderingDevice& rd, const RID& kLbSceneDepth, Vector2i size, std::uint64_t camera,
    const Transform3D& transform)
{
    if (!kLbSceneDepth.is_valid() || size.x <= 0 || size.y <= 0 || !ensure(rd)) return;
    const auto previous = depth_;
    if (!ensureTexture(rd, depth_, depthSize_, size, RenderingDevice::DATA_FORMAT_R32_SFLOAT))
    {
        withdraw(previous);
        return;
    }
    if (previous != depth_) withdraw(previous);
    dispatchCopy(rd, copyShader_, copyPipeline_, sampler_, kLbSceneDepth, depth_, size);
    publish(Published{camera, transform, depth_, size, {}});
}

auto LayerComposite::prepare(RenderingDevice& rd, std::int64_t framebufferFormat, std::int8_t blend, const RID& layer,
    Vector2i slotSize, Draw& out) -> bool
{
    if (!layer.is_valid() || !ensure(rd)) return false;
    auto& pipeline = pipelines_[{blend, framebufferFormat}];
    if (!pipeline.is_valid())
    {
        auto raster = Ref<RDPipelineRasterizationState>{};
        raster.instantiate();
        raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
        auto multisample = Ref<RDPipelineMultisampleState>{};
        multisample.instantiate();
        auto depth = Ref<RDPipelineDepthStencilState>{};
        depth.instantiate();
        pipeline = rd.render_pipeline_create(compositeShader_, framebufferFormat, RenderingDevice::INVALID_FORMAT_ID,
            RenderingDevice::RENDER_PRIMITIVE_TRIANGLES, raster, multisample, depth, slotBlendState(blend));
        if (!pipeline.is_valid()) return false;
    }
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler_, layer));
    out.set = rd.uniform_set_create(bindings, compositeShader_, 0);
    out.pipeline = pipeline;
    out.push = inverseSize(slotSize);
    return out.set.is_valid();
}

} // namespace liberafx::godot_adapter::render_targets

namespace liberafx::godot_adapter {

using namespace godot;

LiberaRenderTargetLayerEffect::~LiberaRenderTargetLayerEffect()
{
    render_targets::withdraw(texture_);
    auto* rd = render_targets::device();
    if (!rd) return;
    if (framebuffer_.is_valid() && rd->framebuffer_is_valid(framebuffer_)) rd->free_rid(framebuffer_);
    for (auto* rid : {&pipeline_, &shader_, &sampler_, &texture_}) render_targets::freeRid(*rd, *rid);
}

void LiberaRenderTargetLayerEffect::configure(std::int32_t callback, std::uint64_t camera, const std::string& slot, bool capture)
{
    set_effect_callback_type(static_cast<EffectCallbackType>(callback));
    camera_ = camera;
    slot_ = slot;
    capture_ = capture;
}

auto LiberaRenderTargetLayerEffect::ensure(RenderingDevice& rd) -> bool
{
    if (shader_.is_valid()) return true;
    if (failed_) return false;
    shader_ = capture_ ? render_targets::compileCompute(rd, false)
        : render_targets::compileRaster(rd, render_targets::depthFragment, "LiberaFX Layer Depth");
    if (capture_ && shader_.is_valid()) pipeline_ = rd.compute_pipeline_create(shader_);
    sampler_ = render_targets::nearestSampler(rd);
    failed_ = !shader_.is_valid() || !sampler_.is_valid() || (capture_ && !pipeline_.is_valid());
    return !failed_;
}

void LiberaRenderTargetLayerEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = render_targets::device();
    if (type != get_effect_callback_type() || !rd || !data) return;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene || !ensure(*rd)) return;
    const auto size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0) return;
    const auto transform = scene->get_cam_transform();
    if (capture_)
    {
        // The layer's colour after its transparent pass: linear, before tone mapping, signed values kept.
        const auto color = buffers->get_color_layer(0, false);
        if (!color.is_valid()) return;
        const auto previous = texture_;
        if (!render_targets::ensureTexture(*rd, texture_, size_, size, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT))
        {
            render_targets::withdraw(previous);
            return;
        }
        if (previous != texture_) render_targets::withdraw(previous);
        render_targets::dispatchCopy(*rd, shader_, pipeline_, sampler_, color, texture_, size, colourTargetLight(*rd, color));
        render_targets::publish(render_targets::Published{camera_, transform, texture_, size, slot_});
        return;
    }
    // The main view's depth of its last frame: layer fragments behind the scene fail Godot's own depth test.
    auto depthSize = Vector2i{};
    const auto kLbSceneDepth = render_targets::lookup(camera_, transform, {}, depthSize);
    const auto depth = buffers->get_depth_texture(false);
    if (!kLbSceneDepth.is_valid() || !depth.is_valid()) return;
    if (framebufferTarget_ != depth || !framebuffer_.is_valid() || !rd->framebuffer_is_valid(framebuffer_))
    {
        if (framebuffer_.is_valid() && rd->framebuffer_is_valid(framebuffer_)) rd->free_rid(framebuffer_);
        auto textures = TypedArray<RID>{};
        textures.append(depth);
        framebuffer_ = rd->framebuffer_create(textures);
        framebufferTarget_ = depth;
        if (!framebuffer_.is_valid()) return;
        const auto format = rd->framebuffer_get_format(framebuffer_);
        if (format != framebufferFormat_)
        {
            render_targets::freeRid(*rd, pipeline_);
            framebufferFormat_ = format;
        }
    }
    if (!pipeline_.is_valid())
    {
        auto raster = Ref<RDPipelineRasterizationState>{};
        raster.instantiate();
        raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
        auto multisample = Ref<RDPipelineMultisampleState>{};
        multisample.instantiate();
        auto depthState = Ref<RDPipelineDepthStencilState>{};
        depthState.instantiate();
        depthState->set_enable_depth_test(true);
        depthState->set_enable_depth_write(true);
        depthState->set_depth_compare_operator(RenderingDevice::COMPARE_OP_GREATER);
        auto blend = Ref<RDPipelineColorBlendState>{};
        blend.instantiate();
        pipeline_ = rd->render_pipeline_create(shader_, framebufferFormat_, RenderingDevice::INVALID_FORMAT_ID,
            RenderingDevice::RENDER_PRIMITIVE_TRIANGLES, raster, multisample, depthState, blend);
        if (!pipeline_.is_valid()) return;
    }
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(render_targets::uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler_, kLbSceneDepth));
    const auto set = rd->uniform_set_create(bindings, shader_, 0);
    if (!set.is_valid()) return;
    const auto push = render_targets::inverseSize(size);
    const auto list = rd->draw_list_begin(framebuffer_, RenderingDevice::DRAW_DEFAULT_ALL, PackedColorArray{}, 1.0, 0,
        Rect2(0, 0, size.x, size.y));
    rd->draw_list_bind_render_pipeline(list, pipeline_);
    rd->draw_list_bind_uniform_set(list, set, 0);
    rd->draw_list_set_push_constant(list, push, std::uint32_t(push.size()));
    rd->draw_list_draw(list, false, 1, 3);
    rd->draw_list_end();
    rd->free_rid(set);
}

} // namespace liberafx::godot_adapter
