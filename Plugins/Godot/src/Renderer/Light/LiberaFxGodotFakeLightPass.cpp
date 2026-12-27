// #150 stage 2, render thread: the passes of the fake lights for one camera (Core/Shared/Shaders/FakeLight): a copy of the
// picture, the normals at 1/n of its size, the sum of all lights there, and the sum onto the picture.
// With MSAA (Forward+) the depth has several samples a pixel: the small passes read the first, the last pass runs once per
// sample and writes the multisampled picture, so an edge takes the light of each of its surfaces.
// Lights of GPU particles are put behind those of the CPU by compute passes (Core/Shared/Shaders/FakeLightRows), which also count
// them: the passes above are then drawn indirectly, with no vertex where no light lives.
#include "LiberaFxGodotFakeLights.h"
#include "LiberaFxGodotColourTarget.h"
#include "LiberaFxGodotShaderCache.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"
#include "Shaders/LiberaFakeLight.h"
#include "Shaders/LiberaFakeLightRows.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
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
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <tuple>

namespace liberafx::godot_adapter::fake_lights {
using namespace godot;

namespace {
using RD = RenderingDevice;
constexpr auto kLbLightBytes = std::uint32_t{32};
constexpr auto kLbIdleFrames = 120;                  // without a light: then the targets go

enum Program : int { Copy, Normals, Light, Resolve, kLbPrograms };
// The resources of FakeLight.shader.json, in its order: their bindings.
enum Binding : int { Lights, SceneDepth, SceneNormal, Picture, SmallNormal, Sum };

using Constants = draw::FakeLightConstants; // a push constant

struct RowConstants final { // FakeLightRows.shader.json, constants
    float toCamera[12];
    std::uint32_t slots[4], rows[4];
    float scale[4];
};
static_assert(sizeof(RowConstants) == 24 * sizeof(float));
constexpr auto kLbCountBytes = std::uint32_t{48}; // counter, then the arguments of the balls and of a whole picture
constexpr auto kLbBallArguments = std::uint32_t{16}, kLbPictureArguments = std::uint32_t{32};

auto device() -> RD*
{
    auto* server = RenderingServer::get_singleton();
    return server ? server->get_rendering_device() : nullptr;
}

void release(RD& rd, RID& rid)
{
    if (rid.is_valid()) rd.free_rid(rid);
    rid = RID{};
}

struct Bound final {
    Binding binding;
    RID rid;
};
} // namespace

struct Pass final {
    std::map<std::pair<int, bool>, RID> shaders;                              // program, multisampled depth
    std::map<std::tuple<int, bool, std::int64_t, int>, RID> pipelines;        // the same, target's format and samples
    std::map<std::int64_t, std::pair<RID, RID>> framebuffers;                 // texture id -> texture, framebuffer
    std::array<RID, 2> rowShaders, rowPipelines; // Collect, Finish
    RID sampler, copy, normals, sum, lights, counts;
    Vector2i copySize, sumSize;
    std::int64_t copyFormat = -1;
    std::uint32_t lightCapacity = 0;
    CameraList lightList;       // of this picture; kept, as eyeRows
    std::vector<float> eyeRows; // lightList.rows from one eye of several
    std::uint32_t step = 0;
    int idle = 0;
    bool failed = false;

    ~Pass()
    {
        auto* rd = device();
        if (!rd) return;
        freeTargets(*rd);
        for (auto& [key, rid] : pipelines) release(*rd, rid);
        for (auto& [key, rid] : shaders) release(*rd, rid);
        for (auto& rid : rowPipelines) release(*rd, rid);
        for (auto& rid : rowShaders) release(*rd, rid);
        release(*rd, sampler);
    }

    void freeTargets(RD& rd)
    {
        // The engine frees a framebuffer together with one of its textures.
        for (auto& [id, item] : framebuffers)
            if (item.second.is_valid() && rd.framebuffer_is_valid(item.second)) rd.free_rid(item.second);
        framebuffers.clear();
        for (auto* rid : {&copy, &normals, &sum, &lights, &counts}) release(rd, *rid);
        copySize = sumSize = Vector2i{};
        lightCapacity = 0;
        copyFormat = -1;
    }

    auto fail(const String& message) -> bool
    {
        if (!failed) UtilityFunctions::push_error("LIBERA FX fake lights: ", message);
        failed = true;
        return false;
    }

    auto shader(RD& rd, int program, bool manySamples) -> RID
    {
        auto& rid = shaders[{program, manySamples}];
        if (rid.is_valid() || failed) return rid;
        namespace text = liberafx::gpu::shaders;
        static constexpr const char* names[kLbPrograms] = {"LiberaFX Fake Light Copy", "LiberaFX Fake Light Normals", "LiberaFX Fake Light",
            "LiberaFX Fake Light Resolve"};
        const char* const sources[kLbPrograms][2] = {{text::kLbFakeLightCopyVertex, text::kLbFakeLightCopyFragment},
            {text::kLbFakeLightNormalsVertex, text::kLbFakeLightNormalsFragment}, {text::kLbFakeLightLightVertex, text::kLbFakeLightLightFragment},
            {text::kLbFakeLightResolveVertex, text::kLbFakeLightResolveFragment}};
        auto fragment = String::utf8(sources[program][1]);
        if (manySamples)
        {
            fragment = fragment.replace("uniform sampler2D _SceneDepth", "uniform sampler2DMS _SceneDepth");
            fragment = fragment.replace("texelFetch(_SceneDepth,ivec2(pixel),0)", "texelFetch(_SceneDepth,ivec2(pixel),gl_SampleID)");
        }
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RD::SHADER_STAGE_VERTEX, String::utf8(sources[program][0]));
        source->set_stage_source(RD::SHADER_STAGE_FRAGMENT, fragment);
        const auto spirv = cachedSpirv(rd, source);
        for (const auto stage : {RD::SHADER_STAGE_VERTEX, RD::SHADER_STAGE_FRAGMENT})
            if (const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(stage); !message.is_empty())
            {
                fail(message);
                return RID{};
            }
        rid = rd.shader_create_from_spirv(spirv, names[program]);
        if (!rid.is_valid()) fail("a shader was not made.");
        return rid;
    }

    auto framebuffer(RD& rd, const RID& texture) -> RID
    {
        for (auto it = framebuffers.begin(); it != framebuffers.end();) // the engine's old pictures
            it = rd.texture_is_valid(it->second.first) && rd.framebuffer_is_valid(it->second.second) ? std::next(it) : framebuffers.erase(it);
        auto& item = framebuffers[texture.get_id()];
        if (!item.second.is_valid())
        {
            auto textures = TypedArray<RID>{};
            textures.append(texture);
            item = {texture, rd.framebuffer_create(textures)};
        }
        return item.second;
    }

    auto texture(RD& rd, Vector2i size, RD::DataFormat format) -> RID
    {
        auto wanted = Ref<RDTextureFormat>{};
        wanted.instantiate();
        wanted->set_format(format);
        wanted->set_width(static_cast<std::uint32_t>(size.x));
        wanted->set_height(static_cast<std::uint32_t>(size.y));
        wanted->set_usage_bits(RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        return rd.texture_create(wanted, view);
    }

    auto prepare(RD& rd, Vector2i size, Vector2i small, RD::DataFormat format, const std::vector<float>& rows,
        std::uint32_t gpuLights) -> bool
    {
        if (!sampler.is_valid())
        {
            auto nearest = Ref<RDSamplerState>{};
            nearest.instantiate();
            sampler = rd.sampler_create(nearest);
        }
        if (copySize != size || copyFormat != format)
        {
            release(rd, copy);
            copy = texture(rd, size, format);
            copySize = size;
            copyFormat = format;
        }
        if (sumSize != small)
        {
            release(rd, normals);
            release(rd, sum);
            normals = texture(rd, small, RD::DATA_FORMAT_A2B10G10R10_UNORM_PACK32);
            sum = texture(rd, small, RD::DATA_FORMAT_R16G16B16A16_SFLOAT);
            sumSize = small;
        }
        const auto bytes = static_cast<std::uint32_t>(rows.size() * sizeof(float));
        if (const auto wanted = bytes + gpuLights * kLbLightBytes; lightCapacity < wanted)
        {
            release(rd, lights);
            lightCapacity = std::max(gpuLights ? wanted : wanted * 2, 1024u);
            lights = rd.storage_buffer_create(lightCapacity);
        }
        if (!copy.is_valid() || !normals.is_valid() || !sum.is_valid() || !lights.is_valid() || !sampler.is_valid())
        {
            copySize = sumSize = Vector2i{};
            lightCapacity = 0;
            return fail("a target was not made.");
        }
        if (bytes == 0) return true;
        auto data = PackedByteArray{};
        data.resize(bytes);
        std::memcpy(data.ptrw(), rows.data(), bytes);
        rd.buffer_update(lights, 0, bytes, data);
        return true;
    }

    // The living lights of the GPU cards behind those of the CPU, and the arguments of every draw.
    auto collectRows(RD& rd, const CameraList& list, const Vector3& eye, std::uint32_t cpuLights, std::uint32_t capacity) -> bool
    {
        static constexpr const char* names[] = {"LiberaFX Fake Light Rows", "LiberaFX Fake Light Counts"};
        const char* const sources[] = {liberafx::gpu::shaders::kLbFakeLightRowsCollect, liberafx::gpu::shaders::kLbFakeLightRowsFinish};
        for (auto index = std::size_t{}; index < rowPipelines.size(); ++index)
        {
            if (rowPipelines[index].is_valid()) continue;
            auto source = Ref<RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(RD::SHADER_STAGE_COMPUTE, String::utf8(sources[index]));
            const auto spirv = cachedSpirv(rd, source);
            if (const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE); !message.is_empty())
                return fail(message);
            if (!rowShaders[index].is_valid()) rowShaders[index] = rd.shader_create_from_spirv(spirv, names[index]);
            rowPipelines[index] = rowShaders[index].is_valid() ? rd.compute_pipeline_create(rowShaders[index]) : RID{};
            if (!rowPipelines[index].is_valid()) return fail("a compute pass was not made.");
        }
        auto start = PackedByteArray{};
        start.resize(kLbCountBytes);
        start.fill(0);
        std::memcpy(start.ptrw(), &cpuLights, sizeof(cpuLights));
        if (!counts.is_valid()) counts = rd.storage_buffer_create(kLbCountBytes, start, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT);
        else rd.buffer_update(counts, 0, kLbCountBytes, start);
        if (!counts.is_valid()) return fail("a buffer was not made.");

        const auto run = [&](std::size_t index, const RID& outputs, const RowConstants& constants, std::uint32_t groups) {
            auto uniforms = TypedArray<RDUniform>{};
            auto binding = 0;
            for (const auto& buffer : {outputs, lights, counts})
            {
                auto value = Ref<RDUniform>{};
                value.instantiate();
                value->set_binding(binding++);
                value->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
                value->add_id(buffer);
                uniforms.append(value);
            }
            const auto set = rd.uniform_set_create(uniforms, rowShaders[index], 0);
            if (!set.is_valid()) return fail("a compute pass was not made.");
            auto push = PackedByteArray{};
            push.resize(sizeof(RowConstants));
            std::memcpy(push.ptrw(), &constants, sizeof(RowConstants));
            const auto pass = rd.compute_list_begin();
            rd.compute_list_bind_compute_pipeline(pass, rowPipelines[index]);
            rd.compute_list_bind_uniform_set(pass, set, 0);
            rd.compute_list_set_push_constant(pass, push, sizeof(RowConstants));
            rd.compute_list_dispatch(pass, groups, 1, 1);
            rd.compute_list_end();
            rd.free_rid(set);
            return true;
        };
        auto constants = RowConstants{};
        constants.rows[2] = capacity;
        for (const auto& card : list.gpu)
        {
            const auto& at = card.rows.toWorld; // to the camera, whose z is backward
            for (auto row = 0; row < 3; ++row)
            {
                const auto turn = row == 2 ? -1.0f : 1.0f;
                for (auto column = 0; column < 3; ++column) constants.toCamera[row * 4 + column] = turn * static_cast<float>(at.basis.rows[row][column]);
                constants.toCamera[row * 4 + 3] = turn * static_cast<float>(at.origin[row] - eye[row]);
            }
            std::copy(card.rows.slots.begin(), card.rows.slots.end(), constants.slots);
            constants.rows[0] = card.rows.capacity;
            constants.rows[1] = card.rows.stride;
            constants.scale[0] = card.unitsPerMetre;
            constants.scale[1] = card.unitsPerMetre * card.unitsPerMetre; // of a light at one host unit
            if (!run(0, card.rows.outputs, constants, (card.rows.capacity + 63) / 64)) return false;
        }
        return run(1, list.gpu.front().rows.outputs, constants, 1);
    }

    auto pipeline(RD& rd, int program, bool manySamples, std::int64_t format, RD::TextureSamples samples) -> RID
    {
        auto& rid = pipelines[{program, manySamples, format, static_cast<int>(samples)}];
        if (rid.is_valid()) return rid;
        auto raster = Ref<RDPipelineRasterizationState>{};
        raster.instantiate();
        // FakeLight.shader.json, "cull": "front". Only the far side of a ball is drawn, so it also works from inside (#558).
        raster->set_cull_mode(program == Light ? RD::POLYGON_CULL_FRONT : RD::POLYGON_CULL_DISABLED);
        auto multisample = Ref<RDPipelineMultisampleState>{};
        multisample.instantiate();
        multisample->set_sample_count(samples);
        if (samples != RD::TEXTURE_SAMPLES_1)
        {
            multisample->set_enable_sample_shading(true);
            multisample->set_min_sample_shading(1);
        }
        auto depth = Ref<RDPipelineDepthStencilState>{};
        depth.instantiate();
        auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
        attachment.instantiate();
        attachment->set_enable_blend(program == Light || program == Resolve);
        attachment->set_src_color_blend_factor(RD::BLEND_FACTOR_ONE);
        attachment->set_dst_color_blend_factor(RD::BLEND_FACTOR_ONE);
        attachment->set_src_alpha_blend_factor(RD::BLEND_FACTOR_ZERO); // the picture keeps its alpha
        attachment->set_dst_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
        auto attachments = TypedArray<RDPipelineColorBlendStateAttachment>{};
        attachments.append(attachment);
        auto blend = Ref<RDPipelineColorBlendState>{};
        blend.instantiate();
        blend->set_attachments(attachments);
        rid = rd.render_pipeline_create(shader(rd, program, manySamples), format, RD::INVALID_FORMAT_ID, RD::RENDER_PRIMITIVE_TRIANGLES,
            raster, multisample, depth, blend);
        return rid;
    }

    auto draw(RD& rd, int program, bool manySamples, const RID& target, const RID& unread, std::initializer_list<Bound> resources, const Constants& constants,
        std::uint32_t vertices, bool clear, bool indirect) -> bool
    {
        // Godot wants every resource that the shader declares: one that this pass does not read is `unread`, which may not be the target.
        auto bound = std::array<RID, Sum + 1>{};
        bound.fill(unread);
        bound[Lights] = lights;
        for (const auto& resource : resources) bound[resource.binding] = resource.rid;
        const auto made = shader(rd, program, manySamples);
        const auto to = framebuffer(rd, target);
        if (!made.is_valid() || !to.is_valid()) return fail("a pass has no target.");
        const auto format = rd.texture_get_format(target);
        const auto state = pipeline(rd, program, manySamples, rd.framebuffer_get_format(to), format->get_samples());
        auto uniforms = TypedArray<RDUniform>{};
        for (auto binding = 0; binding <= Sum; ++binding)
        {
            auto value = Ref<RDUniform>{};
            value.instantiate();
            value->set_binding(binding);
            value->set_uniform_type(binding == Lights ? RD::UNIFORM_TYPE_STORAGE_BUFFER : RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
            if (binding != Lights) value->add_id(sampler);
            value->add_id(bound[static_cast<std::size_t>(binding)]);
            uniforms.append(value);
        }
        const auto set = rd.uniform_set_create(uniforms, made, 0);
        if (!state.is_valid() || !set.is_valid()) return fail("a pass was not made.");
        auto colors = PackedColorArray{};
        if (clear) colors.append(Color(0, 0, 0, 0));
        const auto list = rd.draw_list_begin(to, clear ? RD::DRAW_CLEAR_COLOR_0 : RD::DRAW_DEFAULT_ALL, colors);
        rd.draw_list_bind_render_pipeline(list, state);
        rd.draw_list_bind_uniform_set(list, set, 0);
        auto push = PackedByteArray{};
        push.resize(sizeof(Constants));
        std::memcpy(push.ptrw(), &constants, sizeof(Constants));
        rd.draw_list_set_push_constant(list, push, sizeof(Constants));
        if (indirect) rd.draw_list_draw_indirect(list, false, counts, program == Light ? kLbBallArguments : kLbPictureArguments);
        else rd.draw_list_draw(list, false, 1, vertices);
        rd.draw_list_end();
        rd.free_rid(set);
        return true;
    }

    void render(RD& rd, RenderSceneBuffersRD& buffers, RenderSceneData& scene, const CameraList& list, Vector2i size)
    {
        const auto n = static_cast<int>(step);
        const auto small = Vector2i((size.x + n - 1) / n, (size.y + n - 1) / n);
        const auto manySamples = buffers.get_msaa_3d() != RenderingServer::VIEWPORT_MSAA_DISABLED;
        const auto views = std::max<std::uint32_t>(buffers.get_view_count(), 1);
        for (auto view = std::uint32_t{}; view < views && !failed; ++view)
        {
            const auto picture = buffers.get_color_layer(view, false);
            const auto target = manySamples ? buffers.get_color_layer(view, true) : picture;
            const auto depth = buffers.get_depth_layer(view, manySamples);
            if (!picture.is_valid() || !target.is_valid() || !depth.is_valid()) return;
            // The engine's normals exist in Forward+, and only without MSAA for one sample a pixel.
            auto engineNormal = RID{};
            if (!manySamples && buffers.has_texture("forward_clustered", "normal_roughness"))
                engineNormal = buffers.get_texture_slice("forward_clustered", "normal_roughness", view, 0, 1, 1);
            const auto eye = views > 1 ? scene.get_view_eye_offset(view) : Vector3{};
            if (views > 1)
            {
                eyeRows = list.rows;
                for (auto row = std::size_t{}; row < eyeRows.size(); row += 8)
                {
                    eyeRows[row] -= static_cast<float>(eye.x);
                    eyeRows[row + 1] -= static_cast<float>(eye.y);
                    eyeRows[row + 2] += static_cast<float>(eye.z);
                }
            }
            const auto& rows = views > 1 ? eyeRows : list.rows;
            const auto format = rd.texture_get_format(picture);
            const auto cpuLights = static_cast<std::uint32_t>(rows.size() / 8);
            auto particles = std::uint64_t{};
            for (const auto& card : list.gpu) particles += card.rows.capacity;
            auto limit = list.limit;
            const auto gpuLights = draw::fakeLightRoom(cpuLights, particles, limit) - cpuLights;
            if (const auto* notice = draw::fakeLightNotice(limit)) UtilityFunctions::push_warning(notice);
            if (format.is_null() || !prepare(rd, size, small, format->get_format(), rows, gpuLights)) return;
            const auto indirect = !list.gpu.empty();
            if (indirect && !collectRows(rd, list, eye, cpuLights, cpuLights + gpuLights)) return;
            // Clip = projection * (x, y, -forward, 1), y down, depth 1 near and 0 far.
            const auto projection = views > 1 ? scene.get_view_projection(view) : scene.get_cam_projection();
            const auto& p = projection.columns;
            const auto flat = p[2].w == 0; // orthographic
            auto seen = draw::FakeLightView{};
            seen.width = static_cast<std::uint32_t>(size.x);
            seen.height = static_cast<std::uint32_t>(size.y);
            seen.step = step;
            seen.orthographic = flat;
            seen.scale = {p[0].x, p[1].y};
            seen.shift = {flat ? p[3].x : -p[2].x, flat ? p[3].y : -p[2].y};
            seen.depth = {flat ? p[3].z : -p[2].z, flat ? -p[2].z : p[3].z};
            seen.engineNormals = engineNormal.is_valid();
            seen.pictureLight = colourTargetLight(rd, picture);
            seen.unitsPerMetre = list.unitsPerMetre;
            const auto c = draw::fakeLightConstants(seen);
            const auto normalSource = engineNormal.is_valid() ? engineNormal : picture; // not read then
            if (!draw(rd, Copy, false, copy, picture, {{Picture, picture}}, c, 3, false, indirect) ||
                !draw(rd, Normals, manySamples, normals, picture, {{SceneDepth, depth}, {SceneNormal, normalSource}}, c, 3, false, indirect) ||
                !draw(rd, Light, manySamples, sum, picture, {{SceneDepth, depth}, {SmallNormal, normals}}, c, cpuLights * draw::kLbFakeLightVertices, true, indirect) ||
                !draw(rd, Resolve, manySamples, target, copy,
                    {{SceneDepth, depth}, {SceneNormal, normalSource}, {Picture, copy}, {SmallNormal, normals}, {Sum, sum}}, c, 3, false, indirect))
                return;
        }
    }
};

LiberaFakeLightEffect::LiberaFakeLightEffect() : pass_(std::make_unique<Pass>())
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);
}

LiberaFakeLightEffect::~LiberaFakeLightEffect() = default;

void LiberaFakeLightEffect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("_need", "wanted"), &LiberaFakeLightEffect::need);
}

void LiberaFakeLightEffect::need(bool wanted)
{
    if (get_needs_normal_roughness() != wanted) set_needs_normal_roughness(wanted);
    if (get_access_resolved_color() != wanted) set_access_resolved_color(wanted);
}

void LiberaFakeLightEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT || !rd || !data || pass_->failed) return;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) return;
    const auto size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0) return;
    const auto transform = scene->get_cam_transform();
    const auto& list = pass_->lightList;
    collect(camera_, transform, pass_->lightList);
    if (list.empty())
    {
        if (pass_->step != 0)
        {
            used(camera_, transform, 0);
            pass_->step = 0;
        }
        if (++pass_->idle == kLbIdleFrames)
        {
            pass_->freeTargets(*rd);
            call_deferred("_need", false);
        }
        return;
    }
    pass_->idle = 0;
    pass_->step = std::max(draw::fakeLightStep(resolution(), static_cast<std::uint32_t>(size.x), static_cast<std::uint32_t>(size.y), pass_->step), 1u);
    pass_->render(*rd, *buffers, *scene, list, size);
    used(camera_, transform, pass_->failed ? 0 : pass_->step);
}

} // namespace liberafx::godot_adapter::fake_lights
