#include "LibraFxCpuRibbonPrivateOffscreen.h"
#include "LibraFxGodotRenderTaskQueue.h"
#include "liberafx/internal/LbCpuRibbonEngineSessionInternal.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace liberafx::godot_adapter {
using namespace godot;
using namespace liberafx::topology;
using namespace liberafx::topology::internal;

namespace cpu_ribbon_private_offscreen_detail {
constexpr auto shaderCode =
    "shader_type spatial;\n"
    "render_mode unshaded, cull_disabled, depth_draw_never, blend_mix;\n"
    "uniform sampler2D albedo_texture : source_color, filter_linear;\n"
    "void fragment() {\n"
    "    vec4 texel = texture(albedo_texture, UV);\n"
    "    ALBEDO = texel.rgb * COLOR.rgb;\n"
    "    ALPHA = texel.a * COLOR.a;\n"
    "}\n";
constexpr auto diagnosticShaderCode =
    "shader_type spatial;\n"
    "render_mode unshaded, cull_disabled, depth_draw_never, blend_mix;\n"
    "void fragment() {\n"
    "    ALBEDO = COLOR.rgb;\n"
    "    ALPHA = COLOR.a;\n"
    "}\n";
}

struct CpuRibbonPrivateOffscreenState final {
    std::unique_ptr<CpuRibbonEngineSession> session;
    std::vector<RenderVertex> vertices;
    std::vector<std::uint32_t> indices;
    Ref<ShaderMaterial> sourceMaterial, copiedMaterial;
    Ref<Shader> shader;
    Ref<Texture2D> texture;
    String binding;
    RenderingServer* server = nullptr;
    RenderingDevice* device = nullptr;
    Ref<detail::GpuRenderTaskQueue> queue;
    Ref<ArrayMesh> mesh;
    RID witness, viewport, scenario, camera, instance, environment;
    bool blocked = false, frame = false, frameHasGeometry = false, diagnostic = false;
};

namespace cpu_ribbon_private_offscreen_detail {
struct Transition final {
    bool& active;
    explicit Transition(bool& value) : active(value) { active = true; }
    ~Transition() { active = false; }
};
struct Work final {
    std::shared_ptr<CpuRibbonPrivateOffscreenState> state;
    std::atomic<bool> done{false};
    bool ok = false;
    PackedByteArray pixels;
};

auto& retained()
{
    static auto* values = new std::vector<std::shared_ptr<CpuRibbonPrivateOffscreenState>>();
    return *values;
}

auto run(const std::shared_ptr<CpuRibbonPrivateOffscreenState>& state,
    const std::shared_ptr<Work>& work, std::function<void(Work&)> operation) -> bool
{
    if (!Thread::is_main_thread() || !state->server || !state->device || state->queue.is_null() ||
        state->blocked || RenderingServer::get_singleton() != state->server)
    {
        return false;
    }
    work->state = state;
    try
    {
        if (!state->queue->enqueue([work, operation = std::move(operation)]()
            {
                auto& state = *work->state;
                if (RenderingServer::get_singleton() == state.server &&
                    state.server->get_rendering_device() == state.device)
                {
                    try
                    {
                        operation(*work);
                    }
                    catch (...)
                    {
                        work->ok = false;
                    }
                }
                work->done.store(true, std::memory_order_release);
            }))
        {
            state->blocked = true;
            return false;
        }
        state->server->force_sync(); // CPU queue acknowledgement, not GPU completion.
        if (!work->done.load(std::memory_order_acquire))
        {
            state->blocked = true;
            return false;
        }
        return work->ok;
    }
    catch (...)
    {
        state->blocked = true;
        return false;
    }
}

auto approved(const CpuRibbonPrivateOffscreenState& state) -> bool
{
    if (state.diagnostic)
    {
        return state.copiedMaterial.is_valid() && state.shader.is_valid() &&
            state.shader->get_code() == diagnosticShaderCode &&
            state.copiedMaterial->get_shader() == state.shader;
    }
    return state.sourceMaterial.is_valid() && state.copiedMaterial.is_valid() &&
        state.shader.is_valid() && state.texture.is_valid() &&
        state.sourceMaterial->get_path() == state.binding &&
        state.sourceMaterial->get_shader() == state.shader &&
        state.shader->get_code() == shaderCode &&
        state.sourceMaterial->get_shader_parameter("albedo_texture") == Variant(state.texture) &&
        state.copiedMaterial->get_shader() == state.shader &&
        state.copiedMaterial->get_shader_parameter("albedo_texture") == Variant(state.texture);
}

auto validTransform(const Transform3D& transform) noexcept -> bool
{
    const auto finite = [](const Vector3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    };
    const auto determinant = transform.basis.determinant();
    return finite(transform.origin) && finite(transform.basis.get_column(0)) &&
        finite(transform.basis.get_column(1)) && finite(transform.basis.get_column(2)) &&
        std::isfinite(determinant) && std::abs(determinant) > 1e-8;
}

void detach(RenderingServer& server, CpuRibbonPrivateOffscreenState& state)
{
    if (state.viewport.is_valid())
    {
        server.viewport_set_update_mode(state.viewport, RenderingServer::VIEWPORT_UPDATE_DISABLED);
        server.viewport_set_active(state.viewport, false);
        server.viewport_set_scenario(state.viewport, RID{});
        server.viewport_attach_camera(state.viewport, RID{});
    }
    if (state.instance.is_valid())
    {
        server.instance_set_visible(state.instance, false);
        server.instance_set_scenario(state.instance, RID{});
        server.instance_set_base(state.instance, RID{});
        server.instance_geometry_set_material_override(state.instance, RID{});
    }
}

void freeScene(RenderingServer& server, CpuRibbonPrivateOffscreenState& state)
{
    for (auto* handle : {&state.instance, &state.viewport, &state.camera, &state.scenario, &state.environment})
    {
        if (handle->is_valid())
        {
            server.free_rid(*handle);
            *handle = RID{};
        }
    }
}

auto drainEmpty(CpuRibbonEngineSession& session) noexcept -> bool
{
    auto host = SpawnableHostEvent{};
    auto game = NamedIoEvent{};
    auto serial = std::uint64_t{};
    auto available = false;
    return session.peekHostEvent(host, serial, available) == Result::Ok && !available &&
        session.peekGameIoEvent(game, serial, available) == Result::Ok && !available;
}
}

void LibraCpuRibbonPrivateOffscreen::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("start_private", "package", "project_id", "resource_id",
        "binding", "material", "texture", "approved"), &LibraCpuRibbonPrivateOffscreen::start);
    ClassDB::bind_method(D_METHOD("advance_private", "at", "delta", "camera"),
        &LibraCpuRibbonPrivateOffscreen::advance);
    ClassDB::bind_method(D_METHOD("_test_snapshot_image_texture", "source"),
        &LibraCpuRibbonPrivateOffscreen::testSnapshotImageTexture);
    ClassDB::bind_method(D_METHOD("pixels_private"), &LibraCpuRibbonPrivateOffscreen::pixels);
    ClassDB::bind_method(D_METHOD("retire_private"), &LibraCpuRibbonPrivateOffscreen::retire);
    ClassDB::bind_method(D_METHOD("finish_private"), &LibraCpuRibbonPrivateOffscreen::finish);
}

auto LibraCpuRibbonPrivateOffscreen::testSnapshotImageTexture(const Ref<Texture2D>& source)
    -> Ref<Texture2D>
{
    const auto& version = gdextension_interface::godot_version;
    auto* server = RenderingServer::get_singleton();
    if (!Thread::is_main_thread() || !OS::get_singleton() ||
        OS::get_singleton()->get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1" ||
        version.major != 4 || version.minor != 7 || version.patch != 0 ||
        !version.status || std::strcmp(version.status, "stable") != 0 ||
        !server || !server->get_rendering_device() ||
        source.is_null() || !Object::cast_to<ImageTexture>(source.ptr()) ||
        source->get_width() < 1 || source->get_height() < 1 ||
        source->get_width() > 1024 || source->get_height() > 1024)
    {
        return {};
    }
    // get_image returns a new CPU Image copied from GPU data. It can block;
    // the trusted fixture must not mutate the source during capture.
    try
    {
        const auto image = source->get_image();
        if (image.is_null() || image->get_width() != source->get_width() ||
            image->get_height() != source->get_height() || image->has_mipmaps() ||
            image->get_format() != Image::FORMAT_RGBA8)
        {
            return {};
        }
        return ImageTexture::create_from_image(image);
    }
    catch (...)
    {
        return {};
    }
}

LibraCpuRibbonPrivateOffscreen::~LibraCpuRibbonPrivateOffscreen()
{
    if (state_)
    {
        UtilityFunctions::push_error("CPU Ribbon private offscreen cohort abandoned and retained.");
    }
}

void LibraCpuRibbonPrivateOffscreen::_notification(int what)
{
    if (what == NOTIFICATION_EXIT_TREE && state_ && !finish())
    {
        UtilityFunctions::push_error("CPU Ribbon private scene closure failed; cohort retained.");
    }
}

auto LibraCpuRibbonPrivateOffscreen::start(const PackedByteArray& package,
    const PackedByteArray& projectId, const PackedByteArray& resourceId, const String& binding,
    const Ref<ShaderMaterial>& material, const Ref<Texture2D>& texture, bool approvedValue) -> bool
{
    return startImpl(package, projectId, resourceId, binding, material, texture, approvedValue, false);
}

auto LibraCpuRibbonPrivateOffscreen::startDiagnostic(const PackedByteArray& package,
    const PackedByteArray& projectId) -> bool
{
    return startImpl(package, projectId, {}, {}, {}, {}, true, true);
}

auto LibraCpuRibbonPrivateOffscreen::startImpl(const PackedByteArray& package,
    const PackedByteArray& projectId, const PackedByteArray& resourceId, const String& binding,
    const Ref<ShaderMaterial>& material, const Ref<Texture2D>& texture, bool approvedValue,
    bool diagnostic) -> bool
{
    using namespace cpu_ribbon_private_offscreen_detail;
    if (!diagnostic)
    {
        UtilityFunctions::push_error(
            "Private CPU Ribbon material playback is unavailable: asset authority and GPU resource lifetime are unproven.");
        return false;
    }
    const auto& version = gdextension_interface::godot_version;
    auto* server = RenderingServer::get_singleton();
    if (!Thread::is_main_thread() || transitioning_ || state_ || !retained().empty() ||
        !approvedValue || !is_inside_tree() || !server || !OS::get_singleton() ||
        OS::get_singleton()->get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1" ||
        version.major != 4 || version.minor != 7 || version.patch != 0 ||
        !version.status || std::strcmp(version.status, "stable") != 0 ||
        package.size() <= 0 || package.size() > 128 * 1024 * 1024 ||
        projectId.size() != 16 ||
        (!diagnostic && (resourceId.size() != 16 ||
        !binding.begins_with("res://") || material.is_null() || texture.is_null() ||
        material->get_path() != binding || material->get_shader().is_null() ||
        material->get_shader()->get_code() != shaderCode ||
        material->get_shader_parameter("albedo_texture") != Variant(texture))))
    {
        return false;
    }
    auto* device = server->get_rendering_device();
    if (!device)
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = std::make_shared<CpuRibbonPrivateOffscreenState>();
        state->server = server;
        state->device = device;
        auto result = CpuRibbonEngineSession::create(package.ptr(), static_cast<std::size_t>(package.size()),
            "Godot", "godot.res-path.v1", projectId.ptr(), CoordinateBasis::godot(), state->session, diagnostic);
        if (result != Result::Ok ||
            (!diagnostic && (state->session->descriptor().materialBinding != binding.utf8().get_data() ||
            !std::equal(state->session->descriptor().materialResourceId.begin(),
                state->session->descriptor().materialResourceId.end(), resourceId.ptr()))))
        {
            if (state->session)
            {
                auto shutdown = Result::NotReady;
                (void)state->session->close(shutdown);
            }
            return false;
        }
        state->diagnostic = diagnostic;
        if (diagnostic)
        {
            state->shader.instantiate();
            if (state->shader.is_null())
            {
                return false;
            }
            state->shader->set_code(diagnosticShaderCode);
        }
        else
        {
            state->sourceMaterial = material;
            state->shader = material->get_shader();
            state->texture = texture;
            state->binding = binding;
        }
        state->copiedMaterial.instantiate();
        if (state->copiedMaterial.is_null())
        {
            return false;
        }
        state->copiedMaterial->set_shader(state->shader);
        if (!diagnostic)
        {
            state->copiedMaterial->set_shader_parameter("albedo_texture", texture);
        }
        state->vertices.resize(state->session->vertexCapacity());
        state->indices.resize(state->session->indexCapacity());
        state->queue.instantiate();
        retained().push_back(state); // Pin before render-thread admission.
        state_ = state;
        auto work = std::make_shared<Work>();
        const auto ok = run(state, work, [](Work& task) {
            auto initial = PackedByteArray{};
            if (initial.resize(4) != OK)
            {
                return;
            }
            task.state->witness = task.state->device->storage_buffer_create(4, initial);
            task.ok = task.state->witness.is_valid();
        });
        if (!ok)
        {
            state->blocked = true;
        }
        return ok;
    }
    catch (...)
    {
        if (state_)
        {
            state_->blocked = true;
        }
        return false;
    }
}

auto LibraCpuRibbonPrivateOffscreen::advance(double at, double delta, Camera3D* camera) -> bool
{
    using namespace cpu_ribbon_private_offscreen_detail;
    if (!Thread::is_main_thread() || transitioning_ || !state_ || state_->blocked)
    {
        return false;
    }
    if (!approved(*state_))
    {
        if (!finish())
        {
            UtilityFunctions::push_error("CPU Ribbon authority changed; private cohort retained.");
        }
        return false;
    }
    if (state_->frame || !is_inside_tree() || !camera || !camera->is_inside_tree() ||
        camera->get_projection() != Camera3D::PROJECTION_PERSPECTIVE ||
        camera->get_h_offset() != 0 || camera->get_v_offset() != 0 ||
        !std::isfinite(at) || !std::isfinite(delta) || at < 0 || delta < 0 ||
        !validTransform(get_global_transform()) || !validTransform(camera->get_global_transform()) ||
        !std::isfinite(camera->get_fov()) || camera->get_fov() <= 0 || camera->get_fov() >= 180 ||
        !std::isfinite(camera->get_near()) || !std::isfinite(camera->get_far()) ||
        camera->get_near() <= 0 || camera->get_far() <= camera->get_near())
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        auto draw = DrawCommand{};
        draw.material.value = 1; // Queue-local token, never the material or a fallback.
        auto vertexCount = std::size_t{}, indexCount = std::size_t{};
        auto stamp = CpuRibbonCpuStamp{};
        auto result = state->session->advanceCopy(0, at, delta, draw,
            state->vertices.data(), state->vertices.size(), state->indices.data(), state->indices.size(),
            vertexCount, indexCount, stamp);
        if (result != Result::Ok || !stamp.copySerial || !drainEmpty(*state->session))
        {
            state->blocked = true;
            return false;
        }
        auto positions = PackedVector3Array{};
        auto uv = PackedVector2Array{};
        auto colors = PackedColorArray{};
        auto triangles = PackedInt32Array{};
        if (positions.resize(vertexCount) != OK || uv.resize(vertexCount) != OK ||
            colors.resize(vertexCount) != OK || triangles.resize(indexCount) != OK)
        {
            state->blocked = true;
            return false;
        }
        for (auto index = std::size_t{}; index < vertexCount; ++index)
        {
            const auto& vertex = state->vertices[index];
            positions.set(index, Vector3(vertex.position[0], vertex.position[1], -vertex.position[2]));
            uv.set(index, Vector2(vertex.uv[0], vertex.uv[1]));
            colors.set(index, Color(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]));
        }
        for (auto index = std::size_t{}; index < indexCount; ++index)
        {
            triangles.set(index, static_cast<std::int32_t>(state->indices[index]));
        }
        state->mesh.instantiate();
        if (state->mesh.is_null())
        {
            state->blocked = true;
            return false;
        }
        if (indexCount)
        {
            auto arrays = Array{};
            arrays.resize(Mesh::ARRAY_MAX);
            arrays[Mesh::ARRAY_VERTEX] = positions;
            arrays[Mesh::ARRAY_TEX_UV] = uv;
            arrays[Mesh::ARRAY_COLOR] = colors;
            arrays[Mesh::ARRAY_INDEX] = triangles;
            state->mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
            if (state->mesh->get_surface_count() != 1)
            {
                state->blocked = true;
                return false;
            }
        }
        const auto cameraTransform = camera->get_global_transform();
        const auto effectTransform = get_global_transform();
        const auto fov = camera->get_fov();
        const auto nearPlane = camera->get_near();
        const auto farPlane = camera->get_far();
        state->frameHasGeometry = indexCount != 0;
        auto work = std::make_shared<Work>();
        const auto ok = run(state, work, [cameraTransform, effectTransform, fov, nearPlane, farPlane](Work& task) {
            auto& current = *task.state;
            auto& rendering = *current.server;
            current.scenario = rendering.scenario_create();
            current.viewport = rendering.viewport_create();
            current.camera = rendering.camera_create();
            current.instance = rendering.instance_create();
            current.environment = rendering.environment_create();
            if (!current.scenario.is_valid() || !current.viewport.is_valid() || !current.camera.is_valid() ||
                !current.instance.is_valid() || !current.environment.is_valid())
            {
                return;
            }
            rendering.environment_set_background(current.environment, RenderingServer::ENV_BG_COLOR);
            rendering.environment_set_bg_color(current.environment, Color(0, 0, 0, 0));
            rendering.scenario_set_environment(current.scenario, current.environment);
            rendering.camera_set_perspective(current.camera, fov, nearPlane, farPlane);
            rendering.camera_set_transform(current.camera, cameraTransform);
            rendering.instance_set_base(current.instance, current.mesh->get_rid());
            rendering.instance_set_scenario(current.instance, current.scenario);
            rendering.instance_set_transform(current.instance, effectTransform);
            rendering.instance_geometry_set_material_override(current.instance, current.copiedMaterial->get_rid());
            rendering.instance_set_ignore_culling(current.instance, true);
            rendering.instance_set_visible(current.instance, true);
            rendering.viewport_set_size(current.viewport, 128, 128);
            rendering.viewport_set_clear_mode(current.viewport, RenderingServer::VIEWPORT_CLEAR_ALWAYS);
            rendering.viewport_set_scenario(current.viewport, current.scenario);
            rendering.viewport_attach_camera(current.viewport, current.camera);
            rendering.viewport_set_update_mode(current.viewport, RenderingServer::VIEWPORT_UPDATE_ONCE);
            rendering.viewport_set_active(current.viewport, true);
            current.frame = true;
            task.ok = true;
        });
        if (!ok)
        {
            state->blocked = true;
        }
        return ok;
    }
    catch (...)
    {
        state_->blocked = true;
        return false;
    }
}

auto LibraCpuRibbonPrivateOffscreen::pixels() -> PackedByteArray
{
    using namespace cpu_ribbon_private_offscreen_detail;
    if (!Thread::is_main_thread() || transitioning_ || !state_ || state_->blocked)
    {
        return {};
    }
    if (!approved(*state_))
    {
        if (!finish())
        {
            UtilityFunctions::push_error("CPU Ribbon authority changed; private cohort retained.");
        }
        return {};
    }
    if (!state_->frame || !state_->frameHasGeometry)
    {
        return {};
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto work = std::make_shared<Work>();
        if (!run(state_, work, [](Work& task) {
            auto& state = *task.state;
            if (state.server->viewport_get_render_info(state.viewport,
                RenderingServer::VIEWPORT_RENDER_INFO_TYPE_VISIBLE,
                RenderingServer::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME) <= 0)
            {
                return;
            }
            auto image = state.server->texture_2d_get(state.server->viewport_get_texture(state.viewport));
            if (image.is_null() || image->get_width() != 128 || image->get_height() != 128)
            {
                return;
            }
            image->convert(Image::FORMAT_RGBA8);
            task.pixels = image->get_data();
            task.ok = task.pixels.size() == 128 * 128 * 4;
        }))
        {
            return {};
        }
        return work->pixels;
    }
    catch (...)
    {
        state_->blocked = true;
        return {};
    }
}

auto LibraCpuRibbonPrivateOffscreen::retire() -> bool
{
    using namespace cpu_ribbon_private_offscreen_detail;
    if (!Thread::is_main_thread() || transitioning_ || !state_ || state_->blocked || !state_->frame)
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        auto work = std::make_shared<Work>();
        const auto ok = run(state, work, [](Work& task) {
            auto& current = *task.state;
            detach(*current.server, current);
            // Restricted Godot 4.7.0 stable: buffer_get_data flushes and
            // waits all frame driver fences after final viewport detachment.
            if (!current.witness.is_valid() ||
                current.device->buffer_get_data(current.witness, 0, 4).size() != 4)
            {
                return;
            }
            freeScene(*current.server, current);
            current.frame = false;
            task.ok = true;
        });
        if (!ok)
        {
            state->blocked = true;
            return false;
        }
        state->mesh.unref();
        return true;
    }
    catch (...)
    {
        state_->blocked = true;
        return false;
    }
}

auto LibraCpuRibbonPrivateOffscreen::finish() -> bool
{
    using namespace cpu_ribbon_private_offscreen_detail;
    if (!Thread::is_main_thread() || transitioning_ || !state_ || state_->blocked)
    {
        return false;
    }
    if (state_->frame && !retire())
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        auto work = std::make_shared<Work>();
        if (!run(state, work, [](Work& task) {
            auto& current = *task.state;
            if (!current.witness.is_valid())
            {
                return;
            }
            current.device->free_rid(current.witness);
            current.witness = RID{};
            task.ok = true;
        }))
        {
            state->blocked = true;
            return false;
        }
        auto shutdown = Result::NotReady;
        if (state->session->close(shutdown) != Result::Ok)
        {
            state->blocked = true;
            return false;
        }
        state->session.reset();
        const auto found = std::find(retained().begin(), retained().end(), state);
        if (found != retained().end())
        {
            retained().erase(found);
        }
        state_.reset();
        if (shutdown != Result::Ok)
        {
            UtilityFunctions::push_error("CPU Ribbon private Host shutdown failed.");
            return false;
        }
        return true;
    }
    catch (...)
    {
        state_->blocked = true;
        return false;
    }
}

void registerCpuRibbonPrivateOffscreen()
{
    ClassDB::register_class<LibraCpuRibbonPrivateOffscreen>();
}
}
