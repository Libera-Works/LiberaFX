#include "LiberaFxGodotFluid3DVolume.h"
#include "../Gpu/LiberaFxGodotRaster.h"
#include "../Gpu/LiberaFxGodotColourTarget.h"
#include "LiberaFluid3DExtentShader.h"
#include "LiberaFluid3DVolumeLitShader.h"
#include "LiberaFluid3DVolumeShader.h"
#include "LiberaFxGodotWaterExtent.h"
#include "../Gpu/LiberaFxGodotPostProcess.h"
#include "../Gpu/LiberaFxGodotScreenEffect.h"
#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotViewports.h"
#include "LiberaFxGodotWorld.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;

// Module constants (std140): DomainToHost, ViewProjection, seven vectors, five more for the lit draw, then Scene, SceneMap and Forward.
constexpr auto constantBytes = 64u * 2 + 16u * 7;
constexpr auto litConstantBytes = constantBytes + 16u * 5;
constexpr auto sceneBytes = 16u * 3;
// The extent's: the same two matrices, then PreViewTranslation, Camera, Grid, Domain and Forward.
constexpr auto extentConstantBytes = 64u * 2 + 16u * 5;

std::mutex registryMutex;
std::vector<std::weak_ptr<VolumeDraw>>& registry()
{
    static std::vector<std::weak_ptr<VolumeDraw>> volumes;
    return volumes;
}

// A picture that is drawn this frame, by its render target: what its camera sees. Guarded by registryMutex.
struct Picture final {
    std::uint64_t target = 0, scenario = 0;
    std::uint32_t cullMask = 0;
};
std::vector<Picture> pictures;

using raster::device;
using raster::uniform;

void putMatrix(std::uint8_t* target, const float* columns)
{
    std::memcpy(target, columns, 64);
}

void transformColumns(const Transform3D& t, float* columns)
{
    for (auto column = 0; column < 3; ++column)
    {
        const auto axis = t.basis.get_column(column);
        columns[column * 4 + 0] = float(axis.x);
        columns[column * 4 + 1] = float(axis.y);
        columns[column * 4 + 2] = float(axis.z);
        columns[column * 4 + 3] = 0;
    }
    columns[12] = float(t.origin.x);
    columns[13] = float(t.origin.y);
    columns[14] = float(t.origin.z);
    columns[15] = 1;
}

enum class Kind { Plain, Lit, Extent };

auto compile(RenderingDevice& rd, Kind kind, bool manySamples = false) -> RID
{
    namespace shaders = liberafx::gpu::shaders;
    const char* const sources[3][2] = {{shaders::kLbFluid3DVolumeVolumeVertex, shaders::kLbFluid3DVolumeVolumeFragment},
        {shaders::kLbFluid3DVolumeLitVolumeVertex, shaders::kLbFluid3DVolumeLitVolumeFragment},
        {shaders::kLbFluid3DExtentExtentVertex, shaders::kLbFluid3DExtentExtentFragment}};
    const auto* text = sources[static_cast<int>(kind)];
    auto fragment = String::utf8(text[1]);
    // Of a multisampled depth the first sample counts: the last argument of texelFetch is the sample then.
    if (manySamples) fragment = fragment.replace("uniform sampler2D _SceneDepth", "uniform sampler2DMS _SceneDepth");
    auto error = String{};
    const auto rid = raster::shader(rd, String::utf8(text[0]), fragment, "LiberaFX Fluid 3D volume", error);
    if (!rid.is_valid()) ERR_PRINT("LiberaFX Fluid 3D volume shader: " + error);
    return rid;
}

// light: what the target stores for 1.0 of light; 0: the values are written as they are.
auto pipeline(RenderingDevice& rd, const RID& shader, std::int64_t format, float light,
    RenderingDevice::TextureSamples samples = RenderingDevice::TEXTURE_SAMPLES_1) -> RID
{
    // Premultiplied: colour + destination × (1 - alpha).
    auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
    attachment.instantiate();
    attachment->set_enable_blend(light > 0);
    attachment->set_src_color_blend_factor(RenderingDevice::BLEND_FACTOR_CONSTANT_COLOR);
    attachment->set_dst_color_blend_factor(RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    attachment->set_color_blend_op(RenderingDevice::BLEND_OP_ADD);
    attachment->set_src_alpha_blend_factor(RenderingDevice::BLEND_FACTOR_ONE);
    attachment->set_dst_alpha_blend_factor(RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    attachment->set_alpha_blend_op(RenderingDevice::BLEND_OP_ADD);
    const auto blend = raster::blendState(attachment);
    blend->set_blend_constant(Color(light, light, light, 1));
    auto options = raster::PipelineOptions{};
    options.samples = samples;
    return raster::pipeline(rd, shader, format, blend, options);
}

auto framebuffer(RenderingDevice& rd, const RID& wanted, RID& target, RID& own) -> bool
{
    if (target == wanted && own.is_valid() && rd.framebuffer_is_valid(own)) return true;
    if (own.is_valid() && rd.framebuffer_is_valid(own)) rd.free_rid(own);
    auto textures = TypedArray<RID>{};
    textures.append(wanted);
    own = rd.framebuffer_create(textures);
    target = wanted;
    return own.is_valid();
}

void drawBox(RenderingDevice& rd, const RID& target, const RID& pipelineRid, const RID& shader, const TypedArray<RDUniform>& bindings, Vector2i size)
{
    const auto set = rd.uniform_set_create(bindings, shader, 0);
    if (!set.is_valid()) return;
    const auto list = rd.draw_list_begin(target, 0, PackedColorArray(), 1.0, 0, Rect2(0, 0, size.x, size.y));
    rd.draw_list_bind_render_pipeline(list, pipelineRid);
    rd.draw_list_bind_uniform_set(list, set, 0);
    rd.draw_list_draw(list, false, 1, 36); // 6 faces × 2 triangles
    rd.draw_list_end();
    rd.free_rid(set);
}
} // namespace

namespace {
// Main thread. The effect that draws water before the transparent things works only while there is water: on the Mobile renderer it
// ends a pass that a scene with nothing but smoke keeps whole.
std::vector<std::uint64_t> waterEffects;
bool hasWater = false;

void updateWater()
{
    auto found = false;
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        for (const auto& item : registry()) if (const auto volume = item.lock(); volume && volume->settings.model == 2) found = true;
    }
    if (found == hasWater) return;
    hasWater = found;
    waterEffects.erase(std::remove_if(waterEffects.begin(), waterEffects.end(), [&](const auto id) {
        auto* effect = Object::cast_to<LiberaFluid3DVolumeEffect>(ObjectDB::get_instance(id));
        if (effect) effect->set_enabled(hasWater);
        return !effect;
    }), waterEffects.end());
    if (!hasWater) water_extent::none();
}
} // namespace

namespace {
// Main thread.
std::map<std::uint64_t, std::uint64_t> prepared; // a camera and the compositor of its own that it was prepared with (0: none)
std::map<std::uint64_t, std::uint64_t> targets;  // a viewport and its render target
std::vector<std::uint64_t> compositors;          // that got the effects
bool following = false;

void prepare(Camera3D& camera)
{
    const auto own = [&] { const auto compositor = camera.get_compositor(); return compositor.is_valid() ? std::uint64_t{compositor->get_instance_id()} : 0; };
    const auto id = std::uint64_t{camera.get_instance_id()};
    if (const auto known = prepared.find(id); known != prepared.end() && known->second == own()) return;
    auto shared = false;
    const auto compositor = drawingCompositor(&camera, shared);
    prepared[id] = own();
    auto effects = compositor->get_compositor_effects();
    auto place = effects.size(); // before what changes the finished picture
    for (auto index = effects.size() - 1; index >= 0; --index)
    {
        auto* effect = effects[index].operator Object*();
        if (Object::cast_to<LiberaFluid3DVolumeEffect>(effect)) return;
        if (Object::cast_to<LiberaPostProcessEffect>(effect) || Object::cast_to<LiberaScreenEffect>(effect)) place = index;
    }
    for (const auto water : {false, true})
    {
        auto effect = Ref<LiberaFluid3DVolumeEffect>{};
        effect.instantiate();
        if (water)
        {
            effect->drawWater();
            effect->set_enabled(hasWater);
            waterEffects.push_back(effect->get_instance_id());
        }
        effects.insert(place, effect);
    }
    compositor->set_compositor_effects(effects);
    compositors.push_back(compositor->get_instance_id());
}

// The scene that is open in the editor is saved with its Compositor.
void takeAway()
{
    for (const auto id : compositors)
    {
        auto* compositor = Object::cast_to<Compositor>(ObjectDB::get_instance(ObjectID(id)));
        if (!compositor) continue;
        auto effects = compositor->get_compositor_effects();
        for (auto index = effects.size() - 1; index >= 0; --index)
            if (Object::cast_to<LiberaFluid3DVolumeEffect>(effects[index].operator Object*())) effects.remove_at(index);
        compositor->set_compositor_effects(effects);
    }
    compositors.clear();
    prepared.clear();
}

// frame_pre_draw, while there is a volume: every camera that draws one has the effects, whenever it came.
void look()
{
    auto volumes = std::vector<std::shared_ptr<VolumeDraw>>{};
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        for (const auto& item : registry()) if (auto volume = item.lock()) volumes.push_back(std::move(volume));
    }
    auto seen = std::vector<Picture>{};
    auto known = std::map<std::uint64_t, std::uint64_t>{};
    for (const auto id : viewports::drawing())
    {
        auto* viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(ObjectID(id)));
        auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
        if (!camera || !camera->is_inside_tree()) continue;
        const auto world = worldOf(*viewport);
        if (world.is_null()) continue;
        auto picture = Picture{0, static_cast<std::uint64_t>(world->get_scenario().get_id()), camera->get_cull_mask()};
        if (std::none_of(volumes.begin(), volumes.end(), [&](const auto& volume) { return volume->seenBy(picture.scenario, picture.cullMask); })) continue;
        const auto target = targets.find(id);
        picture.target = target != targets.end() ? target->second
            : static_cast<std::uint64_t>(RenderingServer::get_singleton()->viewport_get_render_target(viewport->get_viewport_rid()).get_id());
        known[id] = picture.target;
        prepare(*camera);
        seen.push_back(picture);
    }
    targets = std::move(known);
    std::lock_guard<std::mutex> lock(registryMutex);
    pictures = std::move(seen);
}

void follow(bool on)
{
    auto* server = RenderingServer::get_singleton();
    if (!server || on == following) return;
    const auto call = callable_mp_static(&look);
    if (on)
    {
        following = server->connect("frame_pre_draw", call) == OK;
        return;
    }
    server->disconnect("frame_pre_draw", call);
    following = false;
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        pictures.clear();
    }
    if (inEditor()) takeAway();
}
} // namespace

void registerVolume(const std::shared_ptr<VolumeDraw>& volume)
{
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        auto& volumes = registry();
        volumes.erase(std::remove_if(volumes.begin(), volumes.end(), [](const auto& item) { return item.expired(); }), volumes.end());
        volumes.push_back(volume);
    }
    updateWater();
    follow(true);
}

void unregisterVolume(const std::shared_ptr<VolumeDraw>& volume)
{
    auto any = false;
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        auto& volumes = registry();
        volumes.erase(std::remove_if(volumes.begin(), volumes.end(), [&](const auto& item) {
            const auto locked = item.lock();
            return !locked || locked == volume;
        }), volumes.end());
        any = !volumes.empty();
    }
    updateWater();
    if (!any) follow(false);
}

void registerVolumeClasses()
{
    ClassDB::register_class<LiberaFluid3DVolumeEffect>();
}

LiberaFluid3DVolumeEffect::LiberaFluid3DVolumeEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

void LiberaFluid3DVolumeEffect::drawWater()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);
}

LiberaFluid3DVolumeEffect::~LiberaFluid3DVolumeEffect()
{
    if (auto* rd = device())
    {
        for (auto* program : {&plain_[0], &plain_[1], &lit_[0], &lit_[1], &extent_})
        {
            for (auto& [format, rid] : program->pipelines) if (rid.is_valid()) rd->free_rid(rid);
            if (program->shader.is_valid()) rd->free_rid(program->shader);
        }
        for (auto* rid : {&framebuffer_, &extentFramebuffer_}) if (rid->is_valid() && rd->framebuffer_is_valid(*rid)) rd->free_rid(*rid);
        for (auto* rid : {&constants_, &extentConstants_, &sampler_, &nearest_, &blackVolume_}) if (rid->is_valid()) rd->free_rid(*rid);
    }
}

void LiberaFluid3DVolumeEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != get_effect_callback_type() || !rd || !data) return;
    const auto early = type == EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) return;
    // The next camera may have no water, or may not even draw volumes.
    if (!early && water_extent::isWritten())
    {
        if (const auto extent = water_extent::current(); extent.is_valid())
            rd->texture_clear(extent, Color(water_extent::kLbNoWater, water_extent::kLbNoWater, 0, 0), 0, 1, 0, 1);
        water_extent::written(false);
    }
    const auto manySamples = buffers->get_msaa_3d() != RenderingServer::VIEWPORT_MSAA_DISABLED;
    // Mobile keeps no multisampled picture between the opaque and the transparent things: its water is drawn after both, and nothing fades.
    const auto waterLast = manySamples && RenderingServer::get_singleton()->get_current_rendering_method() == String("mobile");
    if (early && waterLast) return;
    auto volumes = std::vector<std::shared_ptr<VolumeDraw>>{};
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        const auto target = static_cast<std::uint64_t>(buffers->get_render_target().get_id());
        const auto picture = std::find_if(pictures.begin(), pictures.end(), [&](const auto& item) { return item.target == target; });
        if (picture == pictures.end()) return;
        for (const auto& item : registry()) if (auto locked = item.lock(); locked && locked->seenBy(picture->scenario, picture->cullMask) && early == (locked->settings.model == 2 && !waterLast)) volumes.push_back(locked);
    }
    if (volumes.empty()) return;
    const auto direct = early && manySamples; // the transparent things go on in the multisampled picture
    const auto color = direct ? buffers->get_color_layer(0, true) : buffers->get_color_texture(false);
    const auto depth = buffers->get_depth_layer(0, manySamples);
    if (!color.is_valid() || !framebuffer(*rd, color, target_, framebuffer_)) return;
    const auto format = rd->framebuffer_get_format(framebuffer_);
    const auto pipelineOf = [&](Program& program, bool lit) -> RID {
        if (!program.shader.is_valid()) program.shader = compile(*rd, lit ? Kind::Lit : Kind::Plain, manySamples);
        if (!program.shader.is_valid()) return RID{};
        auto& rid = program.pipelines[format];
        if (!rid.is_valid()) rid = pipeline(*rd, program.shader, format, colourTargetLight(*rd, color), rd->texture_get_format(color)->get_samples());
        return rid;
    };
    if (!constants_.is_valid())
    {
        constants_ = rd->uniform_buffer_create(litConstantBytes + sceneBytes);
        extentConstants_ = rd->uniform_buffer_create(extentConstantBytes);
        nearest_ = raster::sampler(*rd, false);
        if (!constants_.is_valid() || !extentConstants_.is_valid() || !nearest_.is_valid()) return;
    }
    if (!sampler_.is_valid())
    {
        // Hardware trilinear, clamped: the shader keeps uvw inside the outer cell centres.
        sampler_ = raster::sampler(*rd, true);
        if (!sampler_.is_valid()) return;
    }
    if (!blackVolume_.is_valid())
    {
        // The Heat stand-in of an asset source without one.
        auto zero = PackedByteArray{};
        zero.resize(8);
        zero.fill(0);
        blackVolume_ = raster::texture(*rd, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT,
            {1, 1, 1}, zero);
        if (!blackVolume_.is_valid()) return;
    }
    // World to clip: the render projection (already Vulkan-corrected: y down, reversed [0, 1] depth) after the view.
    const auto projection = scene->get_cam_projection();
    const auto view = scene->get_cam_transform().affine_inverse();
    float viewColumns[16];
    transformColumns(view, viewColumns);
    float viewProjection[16];
    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
        {
            auto sum = 0.0f;
            for (auto k = 0; k < 4; ++k) sum += float(projection.columns[k][row]) * viewColumns[column * 4 + k];
            viewProjection[column * 4 + row] = sum;
        }
    const auto orthographic = projection.columns[2][3] == 0;
    const auto camera = scene->get_cam_transform();
    const auto size = buffers->get_internal_size();
    // The depth as a distance along the view axis, as the fake lights read it (LiberaFxGodotFakeLightPass.cpp).
    const auto& p = projection.columns;
    const float sceneRead[4] = {float(orthographic ? -1 / p[2].z : p[3].z), float(orthographic ? -p[3].z : p[2].z), orthographic ? 1.0f : 0.0f,
        depth.is_valid() ? 1.0f : 0.0f};
    const auto forward = -camera.basis.get_column(2).normalized();
    for (const auto& volume : volumes)
    {
        auto domainToWorld = Transform3D{};
        const auto& source = volume->source;
        auto light = VolumeDraw::Lit{};
        if (!volume->read(domainToWorld, light) || !source.fields.is_valid() || source.width == 0 || source.height == 0 || source.depth == 0) continue;
        const auto& s = volume->settings;
        auto drawView = liberafx::gpu::Fluid3DDrawView{};
        for (auto row = 0; row < 3; ++row)
        {
            const auto index = static_cast<std::size_t>(row);
            for (auto column = 0; column < 3; ++column) drawView.domainToHost[static_cast<std::size_t>(column * 4 + row)] = domainToWorld.basis.rows[row][column];
            drawView.domainToHost[12 + index] = domainToWorld.origin[row];
            drawView.eye[index] = camera.origin[row];
            drawView.forward[index] = forward[row];
        }
        drawView.cells[0] = source.width;
        drawView.cells[1] = source.height;
        drawView.cells[2] = source.depth;
        drawView.orthographic = orthographic ? 1 : 0;
        auto draw = liberafx::gpu::Fluid3DDrawConstants{};
        if (!liberafx::gpu::makeFluid3DDraw(s, drawView, draw)) continue;
        const auto lit = source.light.is_valid();
        auto& program = (lit ? lit_ : plain_)[manySamples ? 1 : 0];
        const auto pipelineRid = pipelineOf(program, lit);
        if (!pipelineRid.is_valid()) continue;
        const auto byteCount = lit ? litConstantBytes : constantBytes;
        auto bytes = PackedByteArray{};
        bytes.resize(byteCount + sceneBytes);
        bytes.fill(0);
        float columns[16];
        transformColumns(domainToWorld, columns);
        putMatrix(bytes.ptrw(), columns);
        putMatrix(bytes.ptrw() + 64, viewProjection);
        // PreViewTranslation stays 0, then the seven constants of the draw but Forward, which comes after Scene and SceneMap.
        const std::array<float, 4> vectors[7] = {{}, draw.camera, draw.grid, draw.domain, draw.color, draw.look, draw.light};
        std::memcpy(bytes.ptrw() + 128, vectors, sizeof(vectors));
        if (lit) std::memcpy(bytes.ptrw() + constantBytes, light.data(), sizeof(light));
        std::memcpy(bytes.ptrw() + byteCount, sceneRead, sizeof(sceneRead));
        const float samePixel[4] = {1, 1, 0, 0};
        std::memcpy(bytes.ptrw() + byteCount + 16, samePixel, sizeof(samePixel));
        std::memcpy(bytes.ptrw() + byteCount + 32, draw.forward.data(), sizeof(draw.forward));
        if (rd->buffer_update(constants_, 0, byteCount + sceneBytes, bytes) != OK) continue;
        // Bindings: 0 Fields, 1 Heat, 2 LightGrid when lit (sampler3D), then SceneDepth and the constants.
        constexpr auto sampled = RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE;
        const auto heat = source.heat.is_valid() ? source.heat : blackVolume_;
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(uniform(sampled, 0, sampler_, source.fields));
        bindings.append(uniform(sampled, 1, sampler_, heat));
        if (lit) bindings.append(uniform(sampled, 2, sampler_, source.light));
        const auto next = lit ? 3 : 2;
        bindings.append(uniform(sampled, next, nearest_, depth));
        bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER, next + 1, constants_));
        drawBox(*rd, framebuffer_, pipelineRid, program.shader, bindings, size);
        if (!early) continue;
        // Where this water begins and ends, for the particles that are drawn next. Of two waters the last one counts.
        const auto half = Vector2i((size.x + 1) / 2, (size.y + 1) / 2);
        const auto extent = water_extent::texture(half);
        if (!extent.is_valid() || !framebuffer(*rd, extent, extentTarget_, extentFramebuffer_)) continue;
        if (!extent_.shader.is_valid()) extent_.shader = compile(*rd, Kind::Extent);
        if (!extent_.shader.is_valid()) continue;
        auto& extentPipeline = extent_.pipelines[rd->framebuffer_get_format(extentFramebuffer_)];
        if (!extentPipeline.is_valid()) extentPipeline = pipeline(*rd, extent_.shader, rd->framebuffer_get_format(extentFramebuffer_), 0);
        auto own = PackedByteArray{};
        own.resize(extentConstantBytes);
        std::memcpy(own.ptrw(), bytes.ptr(), 128);
        std::memcpy(own.ptrw() + 128, vectors, 64);
        std::memcpy(own.ptrw() + 192, draw.forward.data(), sizeof(draw.forward));
        if (rd->buffer_update(extentConstants_, 0, extentConstantBytes, own) != OK) continue;
        auto few = TypedArray<RDUniform>{};
        few.append(uniform(sampled, 0, sampler_, heat));
        few.append(uniform(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER, 1, extentConstants_));
        drawBox(*rd, extentFramebuffer_, extentPipeline, extent_.shader, few, half);
        water_extent::written(true);
    }
}

} // namespace liberafx::godot_adapter::fluid3d
