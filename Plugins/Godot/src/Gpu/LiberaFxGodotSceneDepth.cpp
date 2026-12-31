// Scene Depth capture and slot mapping (docs/design/world-layers.md W7c).
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaSceneDepth.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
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
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {
RenderingDevice* device() { return RenderingServer::get_singleton() ? RenderingServer::get_singleton()->get_rendering_device() : nullptr; }

// (Re)creates the depth texture at width × height; storage + sampling.
bool ensureTexture(RenderingDevice& rd, int width, int height)
{
    auto& state = kLbSceneDepth();
    if (state.texture.is_valid() && state.width == width && state.height == height) return true;
    if (state.texture.is_valid()) rd.free_rid(state.texture);
    state.texture = RID{};
    state.width = state.height = 0;
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_format(RenderingDevice::DATA_FORMAT_R32_SFLOAT);
    format->set_width(width); format->set_height(height); format->set_depth(1);
    format->set_array_layers(1); format->set_mipmaps(1);
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
                           RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    state.texture = rd.texture_create(format, view);
    if (!state.texture.is_valid()) return false;
    state.width = width;
    state.height = height;
    ++state.generation;
    return true;
}

Ref<RDUniform> uniform(RenderingDevice::UniformType type, int binding, const RID& a, const RID& b = RID{})
{
    auto value = Ref<RDUniform>{};
    value.instantiate();
    value->set_uniform_type(type);
    value->set_binding(binding);
    value->add_id(a);
    if (b.is_valid()) value->add_id(b);
    return value;
}
}

SceneDepthState& kLbSceneDepth()
{
    static SceneDepthState state;
    return state;
}

static void releaseOnRenderThread()
{
    auto& state = kLbSceneDepth();
    if (auto* rd = device(); rd && state.texture.is_valid()) rd->free_rid(state.texture);
    const auto generation = state.generation + 1;
    state = SceneDepthState{}; // a later start finds no depth, as the first one did
    state.generation = generation;
}

void releaseSceneDepth()
{
    auto* server = RenderingServer::get_singleton();
    if (!server) return;
    server->call_on_render_thread(callable_mp_static(&releaseOnRenderThread));
    server->force_sync();
}

// #175: the small copy for CPU particles. Render thread: texture, pending camera, in flight; under lock: the newest.
struct CpuSceneDepthCopy final {
    std::atomic<bool> wanted{false};
    RID texture;
    int width = 0, height = 0;
    bool inFlight = false;
    CpuSceneDepthImage pending;
    std::mutex lock;
    CpuSceneDepthImage latest;
    bool fresh = false;
};
CpuSceneDepthCopy& kLbCpuSceneDepthCopy()
{
    static CpuSceneDepthCopy copy;
    return copy;
}

void setCpuSceneDepthWanted(bool wanted)
{
    kLbCpuSceneDepthCopy().wanted = wanted;
}

bool consumeCpuSceneDepth(CpuSceneDepthImage& out)
{
    auto& copy = kLbCpuSceneDepthCopy();
    const auto guard = std::lock_guard<std::mutex>(copy.lock);
    if (!copy.fresh) return false;
    out = copy.latest;
    copy.fresh = false;
    return true;
}

bool sceneDepthMapping(const Transform3D& simulationToWorld, const std::array<double, 3>& originHost,
    std::array<Vector4, 4>& rows)
{
    rows = {};
    const auto& state = kLbSceneDepth();
    if (!state.valid()) return false;
    const auto toView = state.worldToView * simulationToWorld;
    for (auto row = 0; row < 3; ++row)
    {
        // World to view (R, t) after the simulation: the translation gains R x O, summed in double with t.
        const auto& r = state.worldToView.basis.rows[row];
        const auto shifted = static_cast<double>(toView.origin[row]) + static_cast<double>(r.x) * originHost[0] +
            static_cast<double>(r.y) * originHost[1] + static_cast<double>(r.z) * originHost[2];
        rows[row] = Vector4(toView.basis.rows[row].x, toView.basis.rows[row].y, toView.basis.rows[row].z,
            static_cast<real_t>(shifted));
    }
    rows[3] = Vector4(state.p00, state.p11, 1.0f, 1.0f / float(state.width));
    return true;
}

bool setSceneDepthForTest(const PackedFloat32Array& depth, int width, int height, const Transform3D& worldToView, float p00, float p11)
{
    auto* rd = device();
    if (!rd || width <= 0 || height <= 0 || depth.size() != int64_t(width) * height || !ensureTexture(*rd, width, height)) return false;
    auto bytes = PackedByteArray{};
    bytes.resize(depth.size() * 4);
    std::memcpy(bytes.ptrw(), depth.ptr(), size_t(bytes.size()));
    if (rd->texture_update(kLbSceneDepth().texture, 0, bytes) != OK) return false;
    auto& state = kLbSceneDepth();
    state.worldToView = worldToView;
    state.p00 = p00;
    state.p11 = p11;
    state.supplied = true;
    return true;
}

void ensureSceneDepthCapture(Viewport* viewport)
{
    if (kLbSceneDepth().supplied || !viewport) return;
    auto* camera = viewport->get_camera_3d();
    if (!camera) return;
    auto compositor = camera->get_compositor();
    if (compositor.is_null()) {
        compositor.instantiate();
        camera->set_compositor(compositor);
    }
    auto effects = compositor->get_compositor_effects();
    for (auto i = int64_t{}; i < effects.size(); ++i)
        if (Object::cast_to<LiberaSceneDepthEffect>(effects[i].operator Object*())) { kLbSceneDepth().supplied = true; return; }
    auto effect = Ref<LiberaSceneDepthEffect>{};
    effect.instantiate();
    effects.append(effect);
    compositor->set_compositor_effects(effects);
    kLbSceneDepth().supplied = true;
}

LiberaSceneDepthEffect::LiberaSceneDepthEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);
}

LiberaSceneDepthEffect::~LiberaSceneDepthEffect()
{
    if (auto* rd = device()) {
        if (sampler_.is_valid()) rd->free_rid(sampler_);
        // The small CPU copy is recreated by the next effect that records one.
        auto& copy = kLbCpuSceneDepthCopy();
        if (copy.texture.is_valid()) rd->free_rid(copy.texture);
        copy.texture = RID{};
        copy.width = copy.height = 0;
        copy.inFlight = false;
    }
}

void LiberaSceneDepthEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT || !rd || !data) return;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) return;
    if (!pipeline_.is_valid()) {
        // #311: shared by every camera's effect and freed by the cache only.
        auto error = String{};
        if (!liberafx::godot_adapter::sharedCompute(*rd, liberafx::gpu::shaders::kLbSceneDepth, "LiberaFX Scene Depth", shader_, pipeline_, error))
            return;
        auto samplerState = Ref<RDSamplerState>{};
        samplerState.instantiate();
        sampler_ = rd->sampler_create(samplerState);
    }
    const auto size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0 || !ensureTexture(*rd, size.x, size.y)) return;
    const auto depth = buffers->get_depth_texture(false);
    if (!depth.is_valid()) return;
    // The render projection (reversed, [0, 1] depth): d = clip.z / clip.w = -A + B / e for view distance e,
    // with A = columns[2].z, B = columns[3].z, so e = B / (d + A).
    const auto projection = scene->get_cam_projection();
    // Without perspective clip.w = 1 and d = B - A e, so e = (B - d) / A; the kernel's own fraction is then -1 (SceneDepth.lsl).
    const auto a = double(projection.columns[2].z), b = double(projection.columns[3].z);
    const auto orthographic = projection.columns[2].w == 0;
    if (!(std::abs(orthographic ? a : b) > 0) || !std::isfinite(a) || !std::isfinite(b)) return;
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler_, depth));
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_IMAGE, 1, kLbSceneDepth().texture));
    const auto set = rd->uniform_set_create(bindings, shader_, 0);
    if (!set.is_valid()) return;
    auto constants = PackedByteArray{};
    constants.resize(48);
    const std::uint32_t sizeWords[4] = {std::uint32_t(size.x), std::uint32_t(size.y), 0, 0};
    const float perspective[4] = {0, 0, float(1.0 / b), float(-a / b)};
    const float flat[4] = {float(-1.0 / a), float(b / a + 1.0), 0, 1};
    const auto* transform = orthographic ? flat : perspective;
    const float flags[4] = {1, 0, 0, 0}; // reversed: far (nothing drawn) = 0
    std::memcpy(constants.ptrw(), sizeWords, 16);
    std::memcpy(constants.ptrw() + 16, transform, 16);
    std::memcpy(constants.ptrw() + 32, flags, 16);
    const auto list = rd->compute_list_begin();
    rd->compute_list_bind_compute_pipeline(list, pipeline_);
    rd->compute_list_bind_uniform_set(list, set, 0);
    rd->compute_list_set_push_constant(list, constants, uint32_t(constants.size()));
    rd->compute_list_dispatch(list, uint32_t((size.x + 7) / 8), uint32_t((size.y + 7) / 8), 1);
    rd->compute_list_end();
    rd->free_rid(set);
    // Godot's camera looks down -z; Libera's view looks down +z.
    auto& state = kLbSceneDepth();
    state.worldToView = Transform3D(Basis().scaled(Vector3(1, 1, -1)), Vector3()) * scene->get_cam_transform().affine_inverse();
    const auto mark = orthographic ? -1.0f : 1.0f;
    state.p00 = mark * float(projection.columns[0].x);
    state.p11 = mark * float(std::abs(projection.columns[1].y)); // the Vulkan projection flips y; the texture's row 0 is the top
    if (kLbCpuSceneDepthCopy().wanted) recordCpuCopy(*rd, depth, size, transform, scene->get_cam_transform(), state.p00, state.p11);
}

void LiberaSceneDepthEffect::recordCpuCopy(RenderingDevice& rd, const RID& depth, Vector2i size, const float transform[4],
    const Transform3D& camera, float p00, float p11)
{
    auto& copy = kLbCpuSceneDepthCopy();
    if (copy.inFlight) return;
    const auto step = std::max(1, (std::max(size.x, size.y) + kLbCpuSceneDepthSide - 1) / kLbCpuSceneDepthSide);
    const auto width = size.x / step, height = size.y / step;
    if (width <= 0 || height <= 0) return;
    if (!copy.texture.is_valid() || copy.width != width || copy.height != height) {
        if (copy.texture.is_valid()) rd.free_rid(copy.texture);
        auto format = Ref<RDTextureFormat>{};
        format.instantiate();
        format->set_format(RenderingDevice::DATA_FORMAT_R32_SFLOAT);
        format->set_width(width); format->set_height(height); format->set_depth(1);
        format->set_array_layers(1); format->set_mipmaps(1);
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        copy.texture = rd.texture_create(format, view);
        copy.width = copy.texture.is_valid() ? width : 0;
        copy.height = copy.texture.is_valid() ? height : 0;
        if (!copy.texture.is_valid()) return;
    }
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler_, depth));
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_IMAGE, 1, copy.texture));
    const auto set = rd.uniform_set_create(bindings, shader_, 0);
    if (!set.is_valid()) return;
    auto constants = PackedByteArray{};
    constants.resize(48);
    const std::uint32_t sizeWords[4] = {std::uint32_t(width), std::uint32_t(height), 0, 0};
    const float flags[4] = {1, 0, float(step), 0}; // reversed depth, every step-th texel
    std::memcpy(constants.ptrw(), sizeWords, 16);
    std::memcpy(constants.ptrw() + 16, transform, 16);
    std::memcpy(constants.ptrw() + 32, flags, 16);
    const auto list = rd.compute_list_begin();
    rd.compute_list_bind_compute_pipeline(list, pipeline_);
    rd.compute_list_bind_uniform_set(list, set, 0);
    rd.compute_list_set_push_constant(list, constants, uint32_t(constants.size()));
    rd.compute_list_dispatch(list, uint32_t((width + 7) / 8), uint32_t((height + 7) / 8), 1);
    rd.compute_list_end();
    rd.free_rid(set);
    if (rd.texture_get_data_async(copy.texture, 0, Callable(this, "_libera_cpu_depth")) != OK) return;
    // Libera's view: Right = the camera's +X, Up = +Y, Forward = -Z.
    auto& pending = copy.pending;
    pending.width = width;
    pending.height = height;
    for (auto row = 0; row < 3; ++row) {
        pending.camera[row * 4 + 0] = camera.basis.rows[row].x;
        pending.camera[row * 4 + 1] = camera.basis.rows[row].y;
        pending.camera[row * 4 + 2] = -camera.basis.rows[row].z;
        pending.camera[row * 4 + 3] = camera.origin[row];
    }
    pending.p00 = p00;
    pending.p11 = p11;
    copy.inFlight = true;
}

void LiberaSceneDepthEffect::_libera_cpu_depth(const PackedByteArray& texels)
{
    auto& copy = kLbCpuSceneDepthCopy();
    copy.inFlight = false;
    const auto count = std::size_t(copy.pending.width) * std::size_t(copy.pending.height);
    if (std::size_t(texels.size()) < count * 4) return;
    const auto guard = std::lock_guard<std::mutex>(copy.lock);
    copy.latest.width = copy.pending.width;
    copy.latest.height = copy.pending.height;
    std::copy_n(copy.pending.camera, 16, copy.latest.camera);
    copy.latest.p00 = copy.pending.p00;
    copy.latest.p11 = copy.pending.p11;
    copy.latest.depth.resize(count);
    std::memcpy(copy.latest.depth.data(), texels.ptr(), count * 4);
    copy.fresh = true;
}

void LiberaSceneDepthEffect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("_libera_cpu_depth", "texels"), &LiberaSceneDepthEffect::_libera_cpu_depth);
}

void registerSceneDepthClasses()
{
    ClassDB::register_class<LiberaSceneDepthEffect>();
}

}
