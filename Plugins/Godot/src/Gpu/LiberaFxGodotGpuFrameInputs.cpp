// What Core's frame (LbGpuFrame.h) says of the GPU particles, on the main thread before they are recorded, and the Render Graph view rows of
// the current camera.
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotCameraProjection.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace liberafx::godot_adapter {

auto PackageGpuRenderer::Impl::addSystem(Emitter& emitter, String& error) -> Result
{
    if (emitter.borrows != 0) return Result::Ok;
    emitter.systemId = ++lastSystem;
    emitter.system = gpu::GpuSystem::create(emitter.payload, gpu::GpuSystemKind::Particles,
        static_cast<std::uint32_t>(emitter.program - emitter.payload->programs.data()), emitter.systemId);
    auto why = std::string{};
    const auto added = host->addGpuSystem(emitter.system, scopeOf(emitter.containerId, emitter.instanceId), effectName, &why);
    return added == Result::Ok ? added : fail(error, String::utf8(why.c_str()), added);
}

auto PackageGpuRenderer::Impl::makeFrame(SpawnableHost& owner, bool onlyDraw, String& error) -> Result
{
    if (const auto added = addSources(owner, error); added != Result::Ok) return added;
    if (volumes)
        if (const auto added = volumes->addSystems(owner, effectName, error); added != Result::Ok) return added;
    if (const auto begun = frames.begin(); begun != Result::Ok) return fail(error, "The GPU particles have no frame", begun);
    auto input = LiberaGpuFrameInput{sizeof(LiberaGpuFrameInput), 0, nullptr, onlyDraw ? 1u : 0u, 0};
    auto why = std::string{};
    const auto filled = owner.fillGpuFrame(frames, input, &why);
    frames.end();
    frame = frames.take();
    if (filled == Result::Ok) return filled;
    giveFrame();
    return fail(error, String::utf8(why.c_str()), filled);
}

void PackageGpuRenderer::Impl::giveFrame()
{
    for (auto& emitter : emitters) emitter.step = nullptr;
    if (const auto* given = std::exchange(frame, nullptr)) frames.give(given, given->number);
}

namespace gpu_detail {

using namespace godot;

// The World Fields and the rows of the step into the emitter's staged bytes.
static auto stage(EmitterResources& resources, const LiberaGpuFrame& frame, const LiberaGpuFrameStep& step, String& error) -> Result
{
    constexpr auto own = liberafx::gpu::kLbGpuDiscontinuityRow * 16u; // before them: the scene depth of the texture slots (updateFieldMappings)
    const auto bytes = std::int64_t{step.worldFieldWords} * 4;
    if (resources.fieldMappingData.size() < static_cast<std::int64_t>(kLbFieldMappingBytes) ||
        (resources.worldFieldBytes.size() < bytes && resources.worldFieldBytes.resize(bytes) != OK))
        return fail(error, "Could not stage the values of GPU particles", Result::InsufficientWork);
    std::memcpy(resources.fieldMappingData.ptrw() + own, frame.mappings + step.mappings + own / 4, kLbFieldMappingBytes - own);
    if (bytes != 0) std::memcpy(resources.worldFieldBytes.ptrw(), frame.words + step.worldFields, static_cast<std::size_t>(bytes));
    resources.worldFieldWords = step.values.worldFieldWords;
    resources.worldFieldUpload = step.worldFieldUpload;
    resources.worldFieldFrame = fluidGridFrame();
    for (auto& topology : resources.topologies) topology.born = step.constraintTotal; // #479
    return Result::Ok;
}

auto takeRound(const LiberaGpuFrame& frame, std::uint32_t round, std::vector<Emitter>& emitters, String& error) -> Result
{
    for (auto& emitter : emitters) emitter.step = nullptr;
    auto at = std::size_t{}; // both are in the order in which they were made
    for (auto index = 0u; index < frame.systemCount; ++index)
    {
        const auto& system = frame.systems[index];
        if (system.kind != LIBERA_GPU_SYSTEM_PARTICLES) continue; // a water (PackageFluid3DRenderer::addSystems)
        while (at < emitters.size() && emitters[at].systemId != system.user) ++at;
        if (at == emitters.size()) return fail(error, "The frame of the GPU particles has a system that is gone", Result::InvalidHandle);
        const auto* step = std::find_if(frame.steps, frame.steps + frame.stepCount, [&](const auto& item) { return item.system == index && item.round == round; });
        auto& owner = emitters[at];
        if (step != frame.steps + frame.stepCount)
        {
            owner.step = step;
            if (const auto staged = stage(owner, frame, *step, error); staged != Result::Ok) return staged;
        }
        const auto& scope = frame.scopes[system.scope];
        for (auto topology = 0u; topology < system.topologyCount && topology < owner.topologyDraws.size(); ++topology)
        {
            const auto& from = frame.topologies[system.topologies + topology];
            owner.topologyDraws[topology].width = from.width;
            std::copy(std::begin(from.tint), std::end(from.tint), owner.topologyDraws[topology].tint.begin());
            if (topology < owner.topologies.size())
                std::copy(std::begin(from.pointsToEffect), std::end(from.pointsToEffect), std::begin(owner.topologies[topology].pointsToEffect));
        }
        // And the emitters behind it that draw its particles (#562).
        for (auto next = at; next < emitters.size() && emitters[next].borrows == next - at; ++next)
        {
            auto& emitter = emitters[next];
            emitter.clear = round == 0 && (system.flags & LIBERA_GPU_FRAME_CLEAR) != 0;
            emitter.qualityStopped = (system.flags & LIBERA_GPU_FRAME_STOPPED) != 0;
            emitter.qualityTier = scope.qualityTier;
            emitter.finish = {scope.finishTime, scope.finishProgress};
            emitter.blend = scope.blend;
            emitter.renderTime = system.time;
            std::copy(std::begin(scope.clock), std::end(scope.clock), emitter.clock.begin());
            std::copy(std::begin(system.draw), std::end(system.draw), emitter.renderRows.begin() + 16);
        }
    }
    return Result::Ok;
}

// Render Graph view rows: a camera in effect world space (the space of the draw rows), then its projection (#124).
static void cameraView(SpawnableHost& host, const Camera3D& camera, std::array<float, 20>& out)
{
    const auto local = camera.get_global_transform();
    auto lanes = LiberaGpuFrameCamera{};
    for (auto row = 0; row < 3; ++row)
    {
        // Columns Right, Up, Forward (Godot cameras look down -z), Position.
        for (auto column = 0; column < 3; ++column)
            lanes.cameraToWorld[row * 4 + column] = column == 2 ? -local.basis.rows[row][column] : local.basis.rows[row][column];
        lanes.cameraToWorld[row * 4 + 3] = local.origin[row];
    }
    lanes.cameraToWorld[15] = 1;
    auto lens = defaultHostProjection();
    hostProjection(&camera, lens);
    std::copy(lens.begin(), lens.end(), lanes.projection);
    auto view = LiberaGpuFrameView{};
    gpu::frameView(host.coordinateBasis(), effectOriginOf(host).data(), &lanes, view);
    std::copy(std::begin(view.view), std::end(view.view), out.begin());
    std::copy(std::begin(view.projection), std::end(view.projection), out.begin() + 16);
}

// #285: the view rows + projection of each camera in cameras (ObjectIDs); a camera gone since the groups were made
// draws with fallback.
static void groupViews(SpawnableHost& host, const std::vector<std::uint64_t>& cameras, const std::array<float, 20>& fallback,
    std::vector<std::array<float, 20>>& out)
{
    out.clear();
    for (const auto id : cameras)
    {
        auto view = fallback;
        if (auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(id)))
            cameraView(host, *camera, view);
        out.push_back(view);
    }
}

// The view rows of this frame: the draw's Render View camera; #285 a draw split per camera gets each group's camera
// (emitter.viewCameras, set by updateViewVariants), group 0's in renderRows, and so does each GPU ribbon split per camera
// (topology.viewCameras, updateTopologyViewVariants). Without a camera the rows stay as they were.
void updateRenderView(Emitter& emitter, SpawnableHost& host, const Node3D* root)
{
    auto view = std::array<float, 20>{};
    std::copy_n(emitter.renderRows.begin(), 16, view.begin()); // rows 4-7: the draw rows, not the camera's
    std::copy(emitter.renderProjection.begin(), emitter.renderProjection.end(), view.begin() + 16);
    groupViews(host, emitter.viewCameras, view, emitter.viewGroupRows);
    if (!emitter.viewGroupRows.empty())
    {
        view = emitter.viewGroupRows.front();
    }
    else
    {
        auto* viewport = root ? root->get_viewport() : nullptr;
        auto* shown = viewport ? viewport->get_camera_3d() : nullptr;
        auto* camera = render_views::cameraFor(emitter.sort.view, root, emitter.decal || emitter.light ? render_views::effectCamera(root) : shown); // #128
        if (camera)
            cameraView(host, *camera, view);
    }
    std::copy(view.begin(), view.begin() + 16, emitter.renderRows.begin());
    std::copy(view.begin() + 16, view.end(), emitter.renderProjection.begin());
    for (auto& topology : emitter.particleResources().topologies)
        groupViews(host, topology.viewCameras, view, topology.viewGroupRows);
}

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
