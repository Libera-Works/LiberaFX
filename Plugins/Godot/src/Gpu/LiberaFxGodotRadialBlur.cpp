#include "LiberaFxGodotRadialBlur.h"
#include "LiberaFxGodotRaster.h"
#include "Shaders/LiberaRadialBlur.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::radial_blur {
using namespace godot;

namespace {
using RD = RenderingDevice;
constexpr auto kLbPart = 4;               // the buffer is a quarter of the view in each direction
constexpr auto kLbPointFloats = 12u;      // RadialBlur.shader.json, Points
constexpr auto kLbPlaceVertices = 6u;

struct State final
{
    RID shader, pipeline, sampler, points;
    std::uint32_t capacity = 0;
    std::int64_t format = -1;
    bool failed = false;
};
auto state() -> State&
{
    static auto value = State{};
    return value;
}

auto fail(const String& message) -> bool
{
    if (!state().failed) UtilityFunctions::push_error("LIBERA FX radial blur: ", message);
    state().failed = true;
    return false;
}

auto prepare(RD& rd, std::int64_t format, const std::vector<float>& rows) -> bool
{
    namespace text = liberafx::gpu::shaders;
    auto& all = state();
    if (!all.shader.is_valid())
    {
        auto error = String{};
        all.shader = raster::shader(rd, String::utf8(text::kLbRadialBlurPlaceVertex), String::utf8(text::kLbRadialBlurPlaceFragment), "LiberaFX Radial Blur", error);
        if (!all.shader.is_valid()) return fail(error);
    }
    if (!all.sampler.is_valid()) all.sampler = raster::sampler(rd, false);
    if (!all.pipeline.is_valid() || all.format != format)
    {
        raster::freeRid(rd, all.pipeline);
        auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
        attachment.instantiate();
        attachment->set_enable_blend(true);
        attachment->set_src_color_blend_factor(RD::BLEND_FACTOR_ONE);
        attachment->set_dst_color_blend_factor(RD::BLEND_FACTOR_ONE);
        attachment->set_src_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
        attachment->set_dst_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
        all.pipeline = raster::pipeline(rd, all.shader, format, raster::blendState(attachment));
        all.format = format;
    }
    const auto bytes = static_cast<std::uint32_t>(rows.size() * sizeof(float));
    if (all.capacity < bytes)
    {
        raster::freeRid(rd, all.points);
        all.capacity = std::max(bytes * 2, 1024u);
        all.points = rd.storage_buffer_create(all.capacity);
    }
    if (!all.shader.is_valid() || !all.sampler.is_valid() || !all.pipeline.is_valid() || !all.points.is_valid()) return fail("a pass was not made.");
    auto data = PackedByteArray{};
    data.resize(bytes);
    std::memcpy(data.ptrw(), rows.data(), bytes);
    return rd.buffer_update(all.points, 0, bytes, data) == OK;
}

// Godot's projection here: depth 1 near and 0 far.
auto depthRead(const RenderSceneData& scene) -> std::array<float, 4>
{
    const auto projection = scene.get_cam_projection();
    const auto& p = projection.columns;
    if (p[2].w == 0) return {static_cast<float>(-1 / p[2].z), static_cast<float>(-p[3].z), 1, 0};
    return {static_cast<float>(p[3].z), static_cast<float>(p[2].z), 0, 0};
}
} // namespace

auto draw(RD& rd, RenderSceneBuffersRD& buffers, const RenderSceneData& scene, const std::vector<post_process::RadialBlurPoint>& points) -> Buffer
{
    const auto context = StringName("LiberaFXRadialBlur"), name = StringName("Sum");
    auto result = Buffer{};
    if (points.empty() || state().failed)
    {
        if (buffers.has_texture(context, name)) buffers.clear_context(context);
        return result;
    }
    const auto size = buffers.get_internal_size();
    if (size.x <= 0 || size.y <= 0) return result;
    const auto small = Vector2i((size.x + kLbPart - 1) / kLbPart, (size.y + kLbPart - 1) / kLbPart);
    const auto depth = buffers.get_depth_texture(false);
    const auto texture = buffers.has_texture(context, name) ? buffers.get_texture(context, name)
        : buffers.create_texture(context, name, RD::DATA_FORMAT_R16G16B16A16_SFLOAT,
            std::uint32_t(RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT), RD::TEXTURE_SAMPLES_1, small, 1, 1, true, false);
    if (!texture.is_valid()) return result;

    auto rows = std::vector<float>{};
    rows.reserve(points.size() * kLbPointFloats);
    auto tested = false;
    for (const auto& point : points)
    {
        const auto test = depth.is_valid() ? point.depth : 0.0f;
        tested = tested || test > 0;
        auto row = post_process::radialBlurRow(point);
        row[8] = test;
        rows.insert(rows.end(), row.begin(), row.end());
    }
    auto targets = TypedArray<RID>{};
    targets.append(texture);
    const auto framebuffer = rd.framebuffer_create(targets);
    if (!framebuffer.is_valid()) return result;
    if (prepare(rd, rd.framebuffer_get_format(framebuffer), rows))
    {
        const auto read = depthRead(scene);
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(raster::uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0, state().points));
        bindings.append(raster::uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, state().sampler, depth.is_valid() ? depth : buffers.get_color_layer(0, false)));
        const auto set = rd.uniform_set_create(bindings, state().shader, 0);
        if (set.is_valid())
        {
            const float constants[12] = {1.0f / float(small.x), 1.0f / float(small.y), float(size.x) / float(size.y), 1, read[0], read[1], read[2], read[3], 1, 1, 0, 0};
            auto push = PackedByteArray{};
            push.resize(sizeof(constants));
            std::memcpy(push.ptrw(), constants, sizeof(constants));
            auto clear = PackedColorArray{};
            clear.append(Color(0, 0, 0, 0));
            const auto list = rd.draw_list_begin(framebuffer, RD::DRAW_CLEAR_COLOR_0, clear);
            rd.draw_list_bind_render_pipeline(list, state().pipeline);
            rd.draw_list_bind_uniform_set(list, set, 0);
            rd.draw_list_set_push_constant(list, push, std::uint32_t(push.size()));
            rd.draw_list_draw(list, false, 1, static_cast<std::uint32_t>(points.size()) * kLbPlaceVertices);
            rd.draw_list_end();
            rd.free_rid(set);
            result.texture = texture;
            result.depth = depth;
            result.depthRead = read;
            result.resolves = tested && buffers.get_msaa_3d() != RenderingServer::VIEWPORT_MSAA_DISABLED;
        }
    }
    rd.free_rid(framebuffer);
    return result;
}

void release()
{
    auto& all = state();
    if (auto* rd = raster::device())
        for (auto* rid : {&all.pipeline, &all.shader, &all.sampler, &all.points}) raster::freeRid(*rd, *rid);
    all = State{};
}

} // namespace liberafx::godot_adapter::radial_blur
