#include "LibraFxCpuRibbonOffscreenFixture.h"
#include "LibraFxGodotRenderTaskQueue.h"
#include "liberafx/LbRuntimeResult.h"
#include "liberafx/internal/LbCpuRibbonOffscreenFixture.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>

namespace liberafx::godot_adapter {
using namespace godot;

struct CpuRibbonFixtureFrame final {
    std::uint64_t ticket = 0;
    Ref<ArrayMesh> mesh;
    PackedVector3Array positions;
    PackedInt32Array triangles;
    Array arrays;
    RID viewport, scenario, camera, instance, environment;
};

struct CpuRibbonFixtureState final {
    std::uint64_t host = 0;
    std::shared_ptr<CpuRibbonFixtureState> previous;
    PackedByteArray fixtureBytes;
    std::array<CpuRibbonFixtureFrame, 2> frames{};
    RenderingServer* server = nullptr;
    RenderingDevice* device = nullptr;
    Ref<detail::GpuRenderTaskQueue> queue;
    Ref<Shader> shader;
    Ref<ShaderMaterial> material;
    RID witness;
    bool ready = false, blocked = false, closed = false, completed = false;
};

namespace {
struct Transition final {
    bool& active;
    explicit Transition(bool& value) : active(value) { active = true; }
    ~Transition() { active = false; }
};
struct Work final {
    std::shared_ptr<CpuRibbonFixtureState> state;
    std::atomic<bool> done{false};
    bool ok = false;
    PackedByteArray pixels;
};

auto& retained()
{
    // Unknown submission/completion retains the full native cohort permanently.
    static auto* values = new std::vector<std::shared_ptr<CpuRibbonFixtureState>>();
    return *values;
}

auto onRenderThread(const std::shared_ptr<CpuRibbonFixtureState>& state,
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
        state->server->force_sync(); // CPU queue acknowledgement, never GPU completion.
        if (!work->done.load(std::memory_order_acquire))
        {
            state->blocked = true; // Work may still run later; never enqueue a conflicting operation.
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

auto fitFixture(const std::array<RenderVertex, 1024>& vertices, std::uint32_t vertexCount,
    const std::array<std::uint32_t, 3072>& indices, std::uint32_t indexCount,
    PackedVector3Array& output) -> bool
{
    auto points = std::vector<Vector3>{};
    points.reserve(vertexCount);
    for (auto index = 0u; index < vertexCount; ++index)
    {
        const auto& p = vertices[index].position;
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
        {
            return false;
        }
        points.emplace_back(p[0], p[1], p[2]);
    }
    auto area = Vector3{};
    for (auto index = 0u; index < indexCount; index += 3)
    {
        if (indices[index] >= vertexCount || indices[index + 1] >= vertexCount || indices[index + 2] >= vertexCount)
        {
            return false;
        }
        const auto normal = (points[indices[index + 1]] - points[indices[index]]).cross(
            points[indices[index + 2]] - points[indices[index]]);
        area += Vector3(std::abs(normal.x), std::abs(normal.y), std::abs(normal.z));
    }
    if (!std::isfinite(area.x) || !std::isfinite(area.y) || !std::isfinite(area.z) ||
        (std::max)({area.x, area.y, area.z}) < 1e-10f)
    {
        return false;
    }
    const auto xDominant = area.x >= area.y && area.x >= area.z;
    const auto yDominant = !xDominant && area.y >= area.z;
    const auto axis0 = xDominant ? 1 : 0;
    const auto axis1 = xDominant || yDominant ? 2 : 1;
    auto min0 = (std::numeric_limits<float>::max)();
    auto min1 = min0;
    auto max0 = -min0;
    auto max1 = max0;
    for (const auto& point : points)
    {
        min0 = (std::min)(min0, static_cast<float>(point[axis0]));
        min1 = (std::min)(min1, static_cast<float>(point[axis1]));
        max0 = (std::max)(max0, static_cast<float>(point[axis0]));
        max1 = (std::max)(max1, static_cast<float>(point[axis1]));
    }
    const auto width = max0 - min0;
    const auto height = max1 - min1;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 1e-6f || height < 1e-6f ||
        output.resize(vertexCount) != OK)
    {
        return false;
    }
    for (auto index = 0u; index < vertexCount; ++index)
    {
        const auto x = points[index][axis0] * (1.6f / width) - (min0 + max0) * (0.8f / width);
        const auto y = points[index][axis1] * (1.6f / height) - (min1 + max1) * (0.8f / height);
        if (!std::isfinite(x) || !std::isfinite(y))
        {
            return false;
        }
        output.set(index, Vector3(x, y, 0));
    }
    return true;
}

auto prepareFramePacket(CpuRibbonFixtureFrame& frame,
    const std::array<RenderVertex, 1024>& vertices, std::uint32_t vertexCount,
    const std::array<std::uint32_t, 3072>& indices, std::uint32_t indexCount) -> bool
{
    if (!fitFixture(vertices, vertexCount, indices, indexCount, frame.positions) ||
        frame.triangles.resize(indexCount) != OK)
    {
        return false;
    }
    for (auto index = 0u; index < indexCount; ++index)
    {
        frame.triangles.set(index, static_cast<std::int32_t>(indices[index]));
    }
    frame.arrays.resize(Mesh::ARRAY_MAX);
    if (frame.arrays.size() != Mesh::ARRAY_MAX)
    {
        return false;
    }
    frame.arrays[Mesh::ARRAY_VERTEX] = frame.positions;
    frame.arrays[Mesh::ARRAY_INDEX] = frame.triangles;
    frame.mesh.instantiate();
    if (frame.mesh.is_null())
    {
        return false;
    }
    frame.mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, frame.arrays);
    return frame.mesh->get_surface_count() == 1;
}

auto openNativeFrame(CpuRibbonFixtureState& state, CpuRibbonFixtureFrame& frame) -> bool
{
    auto& rendering = *state.server;
    frame.scenario = rendering.scenario_create();
    frame.viewport = rendering.viewport_create();
    frame.camera = rendering.camera_create();
    frame.instance = rendering.instance_create();
    frame.environment = rendering.environment_create();
    if (!frame.scenario.is_valid() || !frame.viewport.is_valid() || !frame.camera.is_valid() ||
        !frame.instance.is_valid() || !frame.environment.is_valid())
    {
        return false;
    }
    rendering.environment_set_background(frame.environment, RenderingServer::ENV_BG_COLOR);
    rendering.environment_set_bg_color(frame.environment, Color(0, 0, 0, 1));
    rendering.scenario_set_environment(frame.scenario, frame.environment);
    rendering.camera_set_orthogonal(frame.camera, 2, 0.1f, 100);
    rendering.camera_set_transform(frame.camera, Transform3D(Basis{}, Vector3(0, 0, 5)));
    rendering.instance_set_base(frame.instance, frame.mesh->get_rid());
    rendering.instance_set_scenario(frame.instance, frame.scenario);
    rendering.instance_geometry_set_material_override(frame.instance, state.material->get_rid());
    rendering.instance_set_ignore_culling(frame.instance, true);
    rendering.instance_set_visible(frame.instance, true);
    rendering.viewport_set_size(frame.viewport, 64, 64);
    rendering.viewport_set_clear_mode(frame.viewport, RenderingServer::VIEWPORT_CLEAR_ALWAYS);
    rendering.viewport_set_scenario(frame.viewport, frame.scenario);
    rendering.viewport_attach_camera(frame.viewport, frame.camera);
    if (topology::cpuRibbonFixtureBegin(state.host, frame.ticket) != 0)
    {
        return false;
    }
    rendering.viewport_set_update_mode(frame.viewport, RenderingServer::VIEWPORT_UPDATE_ONCE);
    rendering.viewport_set_active(frame.viewport, true);
    return topology::cpuRibbonFixtureRecorded(state.host, frame.ticket) == 0;
}

void closeFrame(RenderingServer& server, CpuRibbonFixtureFrame& frame)
{
    if (frame.viewport.is_valid())
    {
        server.viewport_set_update_mode(frame.viewport, RenderingServer::VIEWPORT_UPDATE_DISABLED);
        server.viewport_set_active(frame.viewport, false);
        server.viewport_set_scenario(frame.viewport, RID{});
        server.viewport_attach_camera(frame.viewport, RID{});
    }
    if (frame.instance.is_valid())
    {
        server.instance_set_visible(frame.instance, false);
        server.instance_set_scenario(frame.instance, RID{});
        server.instance_set_base(frame.instance, RID{});
        server.instance_geometry_set_material_override(frame.instance, RID{});
    }
    for (auto* handle : {&frame.instance, &frame.viewport, &frame.camera, &frame.scenario, &frame.environment})
    {
        if (handle->is_valid())
        {
            server.free_rid(*handle);
            *handle = RID{};
        }
    }
}

void closeNative(CpuRibbonFixtureState& state)
{
    for (auto& frame : state.frames)
    {
        closeFrame(*state.server, frame);
    }
    state.closed = true;
}

auto retireCompletedGeneration(const std::shared_ptr<CpuRibbonFixtureState>& generation) -> bool
{
    if (!generation || !generation->completed)
    {
        return false;
    }
    for (auto& frame : generation->frames)
    {
        if (frame.ticket && topology::cpuRibbonFixtureComplete(generation->host, frame.ticket) != 0)
        {
            return false;
        }
        frame.ticket = 0;
    }
    if (topology::cpuRibbonFixtureRelease(generation->host) != 0)
    {
        return false;
    }
    generation->host = 0;
    return true;
}
}

void LibraCpuRibbonOffscreenFixture::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("start", "fixture"), &LibraCpuRibbonOffscreenFixture::start);
    ClassDB::bind_method(D_METHOD("restart"), &LibraCpuRibbonOffscreenFixture::restart);
    ClassDB::bind_method(D_METHOD("pixels"), &LibraCpuRibbonOffscreenFixture::pixels);
    ClassDB::bind_method(D_METHOD("pixels_for_frame", "frame_index"), &LibraCpuRibbonOffscreenFixture::pixelsForFrame);
    ClassDB::bind_method(D_METHOD("retire_frame", "frame_index"), &LibraCpuRibbonOffscreenFixture::retireFrame);
    ClassDB::bind_method(D_METHOD("advance_frame", "frame_index", "at", "delta"), &LibraCpuRibbonOffscreenFixture::advanceFrame);
    ClassDB::bind_method(D_METHOD("finish"), &LibraCpuRibbonOffscreenFixture::finish);
    ClassDB::bind_method(D_METHOD("finish_force"), &LibraCpuRibbonOffscreenFixture::finishForce);
}

LibraCpuRibbonOffscreenFixture::~LibraCpuRibbonOffscreenFixture()
{
    if (state_)
    {
        UtilityFunctions::push_error("CPU Ribbon fixture was abandoned; its complete cohort remains quarantined.");
    }
}

auto LibraCpuRibbonOffscreenFixture::start(const PackedByteArray& fixture) -> bool
{
    if (!Thread::is_main_thread() || transitioning_)
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    return startImpl(fixture, {});
}

auto LibraCpuRibbonOffscreenFixture::startImpl(const PackedByteArray& fixture,
    const std::shared_ptr<CpuRibbonFixtureState>& previous) -> bool
{
    const auto& version = gdextension_interface::godot_version;
    auto* server = RenderingServer::get_singleton();
    if ((!previous && (state_ || !retained().empty())) ||
        (previous && (state_ != previous || retained().size() != 1 || previous->previous ||
            !previous->closed || previous->blocked)) || !server ||
        !OS::get_singleton() ||
        OS::get_singleton()->get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1" ||
        version.major != 4 || version.minor != 7 || version.patch != 0 ||
        !version.status || std::strcmp(version.status, "stable") != 0 ||
        fixture.size() <= 0 || fixture.size() > 128 * 1024 * 1024)
    {
        return false;
    }
    auto* device = server->get_rendering_device();
    if (!device || (previous && (previous->server != server || previous->device != device)))
    {
        return false;
    }
    try
    {
        auto state = std::make_shared<CpuRibbonFixtureState>();
        state->server = server;
        state->device = device;
        state->previous = previous;
        state->fixtureBytes = fixture;
        auto vertices = std::array<RenderVertex, 1024>{};
        auto indices = std::array<std::uint32_t, 3072>{};
        auto vertexCount = std::uint32_t{};
        auto indexCount = std::uint32_t{};
        const auto result = previous
            ? topology::cpuRibbonFixtureRestart(previous->host, fixture.ptr(), static_cast<std::uint32_t>(fixture.size()),
                vertices.data(), vertices.size(), indices.data(), indices.size(), &vertexCount, &indexCount, &state->host)
            : topology::cpuRibbonFixtureCopy(fixture.ptr(), static_cast<std::uint32_t>(fixture.size()),
                vertices.data(), vertices.size(), indices.data(), indices.size(), &vertexCount, &indexCount, &state->host);
        if (result != 0 || !state->host || vertexCount < 4 || vertexCount > vertices.size() ||
            indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0)
        {
            if (state->host && topology::cpuRibbonFixtureRelease(state->host) != 0)
            {
                retained().push_back(state);
            }
            return false;
        }
        retained().push_back(state); // Own before any native scene or queue operation.
        state_ = state;
        auto frameSerial = std::uint64_t{1};
        for (auto frameIndex = std::size_t{}; frameIndex < state->frames.size(); ++frameIndex)
        {
            auto& frame = state->frames[frameIndex];
            if (frameIndex != 0)
            {
                const auto advanced = topology::cpuRibbonFixtureAdvanceCopy(state->host,
                    1.0 / 60.0, 1.0 / 60.0, vertices.data(), vertices.size(), indices.data(), indices.size(),
                    &vertexCount, &indexCount, &frameSerial);
                if (advanced != 0 || frameSerial != 2 || vertexCount < 4 || vertexCount > vertices.size() ||
                    indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0)
                {
                    state->blocked = true;
                    return false;
                }
            }
            if (topology::cpuRibbonFixtureAcquireFrame(state->host, frameSerial, &frame.ticket) != 0 ||
                !prepareFramePacket(frame, vertices, vertexCount, indices, indexCount))
            {
                state->blocked = true;
                return false;
            }
        }
        state->shader.instantiate();
        if (state->shader.is_null())
        {
            state->blocked = true;
            return false;
        }
        state->shader->set_code("shader_type spatial; render_mode unshaded, cull_disabled, depth_draw_never; "
            "void fragment() { ALBEDO = vec3(1.0); }");
        state->material.instantiate();
        if (state->material.is_null())
        {
            state->blocked = true;
            return false;
        }
        state->material->set_shader(state->shader);
        state->queue.instantiate();
        auto work = std::make_shared<Work>();
        const auto ok = onRenderThread(state, work, [](Work& task)
        {
            auto& current = *task.state;
            auto initial = PackedByteArray{};
            if (initial.resize(4) != OK)
            {
                return;
            }
            current.witness = current.device->storage_buffer_create(4, initial);
            if (!current.witness.is_valid())
            {
                return;
            }
            for (auto& frame : current.frames)
            {
                if (!openNativeFrame(current, frame))
                {
                    return;
                }
            }
            current.ready = true;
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
        if (state_)
        {
            state_->blocked = true;
        }
        return false;
    }
}

auto LibraCpuRibbonOffscreenFixture::restart() -> bool
{
    if (!Thread::is_main_thread() || transitioning_ || !state_ || !state_->ready ||
        state_->closed || state_->blocked || state_->previous)
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    auto old = state_;
    try
    {
        const auto stopped = topology::cpuRibbonFixtureStop(old->host);
        if (stopped != static_cast<std::int32_t>(Result::Busy) &&
            stopped != static_cast<std::int32_t>(Result::Ok))
        {
            old->blocked = true;
            return false;
        }
        auto work = std::make_shared<Work>();
        if (!onRenderThread(old, work, [](Work& task)
            {
                closeNative(*task.state);
                task.ok = true;
            }))
        {
            old->blocked = true;
            return false;
        }
        // Detach closes engine-owned future viewport submission, but it does
        // not release old resources or establish GPU completion.
        if (!startImpl(old->fixtureBytes, old))
        {
            old->blocked = true;
            if (state_)
            {
                state_->blocked = true;
            }
            return false;
        }
        auto staleTicket = std::uint64_t{};
        if (topology::cpuRibbonFixtureAcquireFrame(old->host, 2, &staleTicket) !=
            static_cast<std::int32_t>(Result::NotReady))
        {
            old->blocked = true;
            state_->blocked = true;
            return false;
        }
        return true;
    }
    catch (...)
    {
        old->blocked = true;
        if (state_)
        {
            state_->blocked = true;
        }
        return false;
    }
}

auto LibraCpuRibbonOffscreenFixture::pixels() -> PackedByteArray
{
    return pixelsForFrame(0);
}

auto LibraCpuRibbonOffscreenFixture::pixelsForFrame(int frameIndex) -> PackedByteArray
{
    if (!Thread::is_main_thread() || transitioning_ || !state_ || !state_->ready || state_->closed || state_->blocked ||
        frameIndex < 0 || static_cast<std::size_t>(frameIndex) >= state_->frames.size() ||
        !state_->frames[static_cast<std::size_t>(frameIndex)].ticket)
    {
        return {};
    }
    try
    {
        auto work = std::make_shared<Work>();
        if (!onRenderThread(state_, work, [frameIndex](Work& task)
            {
                auto& state = *task.state;
                const auto& frame = state.frames[static_cast<std::size_t>(frameIndex)];
                const auto draws = state.server->viewport_get_render_info(frame.viewport,
                    RenderingServer::VIEWPORT_RENDER_INFO_TYPE_VISIBLE,
                    RenderingServer::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME);
                if (draws <= 0)
                {
                    return;
                }
                auto image = state.server->texture_2d_get(state.server->viewport_get_texture(frame.viewport));
                if (image.is_null() || image->get_width() != 64 || image->get_height() != 64)
                {
                    return;
                }
                image->convert(Image::FORMAT_RGBA8);
                task.pixels = image->get_data();
                task.ok = task.pixels.size() == 64 * 64 * 4;
            }))
        {
            return {};
        }
        return work->pixels;
    }
    catch (...)
    {
        return {};
    }
}

auto LibraCpuRibbonOffscreenFixture::retireFrame(int frameIndex) -> int
{
    if (!Thread::is_main_thread() || transitioning_)
    {
        return static_cast<int>(Result::Busy);
    }
    if (!state_ || !state_->ready || state_->closed || state_->blocked)
    {
        return static_cast<int>(Result::NotReady);
    }
    if (frameIndex < 0 || static_cast<std::size_t>(frameIndex) >= state_->frames.size())
    {
        return static_cast<int>(Result::InvalidArgument);
    }
    auto& frame = state_->frames[static_cast<std::size_t>(frameIndex)];
    if (!frame.ticket)
    {
        return static_cast<int>(Result::InvalidHandle);
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        auto work = std::make_shared<Work>();
        if (!onRenderThread(state, work, [frameIndex](Work& task)
            {
                auto& current = *task.state;
                if (current.previous &&
                    (!current.previous->closed || current.previous->blocked ||
                        current.previous->server != current.server || current.previous->device != current.device ||
                        !current.previous->witness.is_valid()))
                {
                    return;
                }
                closeFrame(*current.server, current.frames[static_cast<std::size_t>(frameIndex)]);
                if (!current.witness.is_valid() || current.device->buffer_get_data(current.witness, 0, 4).size() != 4)
                {
                    return;
                }
                // The old generation was detached before replacement. The
                // same global drain also covers all of its admitted frames.
                if (current.previous)
                {
                    current.device->free_rid(current.previous->witness);
                    current.previous->witness = RID{};
                    current.previous->completed = true;
                }
                task.ok = true;
            }) || topology::cpuRibbonFixtureComplete(state->host, frame.ticket) != 0)
        {
            topology::cpuRibbonFixtureClose(state->host);
            state->blocked = true;
            return static_cast<int>(Result::NotReady);
        }
        frame = CpuRibbonFixtureFrame{};
        if (state->previous)
        {
            auto previous = state->previous;
            if (!retireCompletedGeneration(previous))
            {
                topology::cpuRibbonFixtureClose(state->host);
                state->blocked = true;
                return static_cast<int>(Result::NotReady);
            }
            auto& entries = retained();
            entries.erase(std::remove(entries.begin(), entries.end(), previous), entries.end());
            state->previous.reset();
        }
        return static_cast<int>(Result::Ok);
    }
    catch (...)
    {
        topology::cpuRibbonFixtureClose(state_->host);
        state_->blocked = true;
        return static_cast<int>(Result::NotReady);
    }
}

auto LibraCpuRibbonOffscreenFixture::advanceFrame(int frameIndex, double at, double delta) -> int
{
    if (!Thread::is_main_thread() || transitioning_)
    {
        return static_cast<int>(Result::Busy);
    }
    if (!state_ || !state_->ready || state_->closed || state_->blocked)
    {
        return static_cast<int>(Result::NotReady);
    }
    if (frameIndex < 0 || static_cast<std::size_t>(frameIndex) >= state_->frames.size())
    {
        return static_cast<int>(Result::InvalidArgument);
    }
    auto& frame = state_->frames[static_cast<std::size_t>(frameIndex)];
    if (frame.ticket)
    {
        return static_cast<int>(Result::InsufficientWork);
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        const auto reserved = topology::cpuRibbonFixtureReserveNext(state->host, &frame.ticket);
        if (reserved != static_cast<std::int32_t>(Result::Ok))
        {
            return reserved;
        }
        auto vertices = std::array<RenderVertex, 1024>{};
        auto indices = std::array<std::uint32_t, 3072>{};
        auto vertexCount = std::uint32_t{};
        auto indexCount = std::uint32_t{};
        auto serial = std::uint64_t{};
        const auto advanced = topology::cpuRibbonFixtureAdvanceReserved(state->host, frame.ticket, at, delta,
            vertices.data(), vertices.size(), indices.data(), indices.size(), &vertexCount, &indexCount, &serial);
        if (advanced == static_cast<std::int32_t>(Result::Busy))
        {
            if (topology::cpuRibbonFixtureAbandon(state->host, frame.ticket) == 0)
            {
                frame.ticket = 0;
                return advanced;
            }
            topology::cpuRibbonFixtureClose(state->host);
            state->blocked = true;
            return static_cast<int>(Result::NotReady);
        }
        if (advanced != 0 || !serial || vertexCount < 4 || vertexCount > vertices.size() ||
            indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0 ||
            !prepareFramePacket(frame, vertices, vertexCount, indices, indexCount))
        {
            topology::cpuRibbonFixtureClose(state->host);
            state->blocked = true;
            return advanced != 0 ? advanced : static_cast<int>(Result::NotReady);
        }
        auto work = std::make_shared<Work>();
        if (!onRenderThread(state, work, [frameIndex](Work& task)
            {
                auto& current = *task.state;
                task.ok = openNativeFrame(current, current.frames[static_cast<std::size_t>(frameIndex)]);
            }))
        {
            topology::cpuRibbonFixtureClose(state->host);
            state->blocked = true;
            return static_cast<int>(Result::NotReady);
        }
        return static_cast<int>(Result::Ok);
    }
    catch (...)
    {
        topology::cpuRibbonFixtureClose(state_->host);
        state_->blocked = true;
        return static_cast<int>(Result::NotReady);
    }
}

auto LibraCpuRibbonOffscreenFixture::finish() -> bool
{
    return finishImpl(false);
}

auto LibraCpuRibbonOffscreenFixture::finishForce() -> bool
{
    return finishImpl(true);
}

auto LibraCpuRibbonOffscreenFixture::finishImpl(bool force) -> bool
{
    if (!Thread::is_main_thread() || transitioning_ || !state_ || !state_->ready || state_->blocked)
    {
        return false;
    }
    auto transition = Transition{transitioning_};
    try
    {
        auto state = state_;
        const auto terminal = force ? topology::cpuRibbonFixtureForce(state->host)
            : topology::cpuRibbonFixtureStop(state->host);
        if (terminal != static_cast<std::int32_t>(Result::Busy) &&
            terminal != static_cast<std::int32_t>(Result::Ok))
        {
            state->blocked = true;
            return false;
        }
        auto work = std::make_shared<Work>();
        if (!onRenderThread(state, work, [](Work& task)
            {
                auto& current = *task.state;
                if (current.previous &&
                    (!current.previous->closed || current.previous->blocked ||
                        current.previous->server != current.server || current.previous->device != current.device ||
                        !current.previous->witness.is_valid()))
                {
                    return;
                }
                closeNative(current);
                // Only Godot 4.7.0 stable: this global-device read drains all
                // previous/current driver frames after detach on this same thread.
                if (!current.witness.is_valid() || current.device->buffer_get_data(current.witness, 0, 4).size() != 4)
                {
                    return;
                }
                if (current.previous)
                {
                    current.device->free_rid(current.previous->witness);
                    current.previous->witness = RID{};
                    current.previous->completed = true;
                }
                current.device->free_rid(current.witness);
                current.witness = RID{};
                current.completed = true;
                task.ok = true;
            }))
        {
            state->blocked = true;
            return false;
        }
        if (!state->completed)
        {
            state->blocked = true;
            return false;
        }
        if ((state->previous && !retireCompletedGeneration(state->previous)) || !retireCompletedGeneration(state))
        {
            state->blocked = true;
            return false;
        }
        auto& entries = retained();
        if (state->previous)
        {
            entries.erase(std::remove(entries.begin(), entries.end(), state->previous), entries.end());
        }
        entries.erase(std::remove(entries.begin(), entries.end(), state), entries.end());
        state_.reset(); // Final resource and Host release occurs on the main thread.
        return true;
    }
    catch (...)
    {
        state_->blocked = true;
        return false;
    }
}

void registerCpuRibbonOffscreenFixture()
{
    ClassDB::register_class<LibraCpuRibbonOffscreenFixture>();
}
}
