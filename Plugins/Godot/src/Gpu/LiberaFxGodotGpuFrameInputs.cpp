// Per-frame Effect Graph inputs of a GPU Particle, read on the main thread before the simulation is recorded:
// burst triggers, the Emitter Matrix with its step delta (#182, FieldMappings rows 22-26), the Owner Discontinuity
// rows (#128, FieldMappings rows 16-21), and the
// Render Graph view rows of the current camera.
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotCameraProjection.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

static auto scopeOf(const Emitter& emitter) -> SpawnableScope
{
    auto scope = SpawnableScope{};
    if (emitter.instanceId != 0)
    {
        scope.kind = SpawnableScopeKind::Instance;
        std::copy(emitter.containerId.begin(), emitter.containerId.end(), scope.containerId);
        scope.instanceId = emitter.instanceId;
    }
    return scope;
}

auto readEmitterValue(const Emitter& emitter, SpawnableHost& host, const NodeId& node, std::array<double, 4>& values,
    std::uint8_t& width) -> Result
{
    if (emitter.inputStep >= 0)
    {
        return host.fixedStepValue(scopeOf(emitter), node.data(), static_cast<std::uint32_t>(emitter.inputStep), values.data(), width);
    }
    return emitter.instanceId == 0 ? host.rootValue(node.data(), values.data(), width)
        : host.childValue(emitter.containerId.data(), emitter.instanceId, node.data(), values.data(), width);
}

auto watchFixedStepInputs(const Emitter& emitter, SpawnableHost& host) -> Result
{
    auto result = Result::Ok;
    const auto watch = [&](const NodeId& node) { if (result == Result::Ok) result = host.watchFixedStepValue(node.data()); };
    if (emitter.hasBurstTrigger) { watch(emitter.burstCountNode); watch(emitter.burstValueNode); }
    if (emitter.dynamicSpawnRate) watch(emitter.spawnRateNode);
    if (emitter.hasEmitterMatrix) for (const auto& row : emitter.emitterRows) watch(row);
    if (emitter.hasDiscontinuity) for (const auto& row : emitter.discontinuityRows) watch(row);
    return result;
}

namespace {

auto readValue(const Emitter& emitter, SpawnableHost& host, const NodeId& node, std::array<double, 4>& values,
    std::uint8_t& width) -> Result
{
    return readEmitterValue(emitter, host, node, values, width);
}

} // namespace

void readBurstInputs(Emitter& emitter, SpawnableHost& host)
{
    if (emitter.hasBurstTrigger && emitter.emissionOpen) {
        auto countVals = std::array<double, 4>{};
        auto valVals = std::array<double, 4>{};
        auto countW = std::uint8_t{}, valW = std::uint8_t{};
        const auto r1 = readValue(emitter, host, emitter.burstCountNode, countVals, countW);
        const auto r2 = readValue(emitter, host, emitter.burstValueNode, valVals, valW);
        if (r1 == Result::Ok && r2 == Result::Ok && countW >= 1 && valW >= 1) {
            const auto total = std::floor(countVals[0]);
            const auto triggers = std::max(0.0, total - emitter.lastBurstCounter);
            emitter.lastBurstCounter = total;
            const auto perTrigger = std::isfinite(valVals[0]) && valVals[0] > 0.0 ? std::floor(valVals[0]) : 0.0;
            const auto add = static_cast<std::uint32_t>(std::min(double(emitter.capacity), triggers * perTrigger));
            if (add > 0) {
                const auto room = emitter.capacity > emitter.pendingBurst ? emitter.capacity - emitter.pendingBurst : 0u;
                emitter.pendingBurst += std::min(room, add);
            }
        }
    }
}

auto readFrameInputs(Emitter& emitter, SpawnableHost& host, String& error) -> Result
{
    readBurstInputs(emitter, host);
    if (emitter.hasEmitterMatrix) {
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = readValue(emitter, host, emitter.emitterRows[row], values, width);
            if (result != Result::Ok || width != 4) return fail(error, "Could not read Emitter Matrix", Result::InvalidValueType);
            for (auto column = 0u; column < 4; ++column) {
                if (!std::isfinite(values[column]) || std::abs(values[column]) > std::numeric_limits<float>::max())
                    return fail(error, "Emitter Matrix is not finite", Result::NonFinite);
                if (row == 3 && std::abs(values[column] - (column == 3 ? 1.0 : 0.0)) > 1e-5)
                    return fail(error, "Emitter Matrix must be affine", Result::InvalidArgument);
                emitter.emitterTransform[row * 4 + column] = static_cast<float>(values[column]);
            }
        }
    }
    // #182: the Emitter Delta Matrix / Position of this step (identity and zero on the first step).
    emitter.emitterDelta.advance(emitter.emitterTransform.data());
    (void)host.gpuBirthSpread(scopeOf(emitter), emitter.nodeId.data(), static_cast<std::uint32_t>(std::max(emitter.inputStep, 0)),
        emitter.birthRows.data()); // #437
    // #128 Owner Discontinuity: six FloatX4 rows, uploaded as they are (row 0 lane 3 and row 1 lane 3 unused).
    if (emitter.hasDiscontinuity) {
        for (auto row = 0u; row < 6u; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = readValue(emitter, host, emitter.discontinuityRows[row], values, width);
            if (result != Result::Ok || width != 4)
                return fail(error, "Could not read GPU Owner Discontinuity", Result::InvalidValueType);
            for (auto lane = 0u; lane < 4u; ++lane) {
                if (!std::isfinite(values[lane]) || std::abs(values[lane]) > std::numeric_limits<float>::max())
                    return fail(error, "GPU Owner Discontinuity is not finite", Result::NonFinite);
                emitter.effectValueRows[row * 4 + lane] = static_cast<float>(values[lane]);
            }
        }
    }
    return Result::Ok;
}

auto writeEffectValues(Emitter& emitter) -> bool
{
    auto& bytes = emitter.particleResources().fieldMappingData;
    if (bytes.size() < static_cast<std::int64_t>(kLbFieldMappingBytes)) return false;
    for (auto lane = 0u; lane < emitter.effectValueRows.size(); ++lane)
        putFloat(bytes.ptrw() + kLbDiscontinuityRow * 16u + lane * 4u, emitter.effectValueRows[lane]);
    for (auto lane = 0u; lane < emitter.emitterDelta.rows.size(); ++lane)
        putFloat(bytes.ptrw() + liberafx::gpu::kLbGpuEmitterDeltaRow * 16u + lane * 4u, emitter.emitterDelta.rows[lane]);
    for (auto lane = 0u; lane < emitter.birthRows.size(); ++lane)
        putFloat(bytes.ptrw() + liberafx::gpu::kLbGpuBirthRow * 16u + lane * 4u, emitter.birthRows[lane]);
    return true;
}

// Render Graph view rows: a camera in effect world space (the space of the draw rows), by the same basis conjugation as
// the CPU Render Graph, then its projection (#124). Effect world is the host scene under an authored draw Matrix, else
// the GPU root's local space.
static auto cameraView(SpawnableHost& host, const Camera3D& camera, std::array<float, 20>& out, String& error) -> Result
{
    auto local = camera.get_global_transform().orthonormalized();
    auto lanes = std::array<double, 16>{};
    for (auto row = 0; row < 3; ++row)
    {
        // Columns Right, Up, Forward (Godot cameras look down -z), Position: renderViewFromHost (#126).
        for (auto column = 0; column < 3; ++column)
            lanes[row * 4 + column] = column == 2 ? -local.basis.rows[row][column] : local.basis.rows[row][column];
        lanes[row * 4 + 3] = local.origin[row];
    }
    lanes[15] = 1;
    auto view = std::array<double, 16>{};
    // #144 stage 5: the camera relative to the instance origin O, like the draw rows (Position - O in double).
    const auto origin = effectOriginOf(host);
    const auto converted = renderViewFromHost(host.coordinateBasis(), lanes.data(), view.data(), origin.data());
    if (converted != Result::Ok) return fail(error, "GPU Render Graph camera conversion failed", converted);
    for (auto index = 0u; index < 16; ++index) out[index] = static_cast<float>(view[index]);
    auto hostLens = defaultHostProjection();
    hostProjection(&camera, hostLens);
    auto projection = std::array<double, 4>{};
    const auto lens = renderProjectionFromHost(host.coordinateBasis(), hostLens.data(), projection.data());
    if (lens != Result::Ok) return fail(error, "GPU Render Graph camera projection failed", lens);
    for (auto lane = 0u; lane < 4u; ++lane) out[16 + lane] = static_cast<float>(projection[lane]);
    return Result::Ok;
}

// #285: the view rows + projection of each camera in cameras (ObjectIDs); a camera gone since the groups were made
// draws with fallback.
static auto groupViews(SpawnableHost& host, const std::vector<std::uint64_t>& cameras, const std::array<float, 20>& fallback,
    std::vector<std::array<float, 20>>& out, String& error) -> Result
{
    out.clear();
    for (const auto id : cameras)
    {
        auto view = fallback;
        if (auto* camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(id)))
            if (const auto result = cameraView(host, *camera, view, error); result != Result::Ok) return result;
        out.push_back(view);
    }
    return Result::Ok;
}

// The view rows of this frame: the draw's Render View camera; #285 a draw split per camera gets each group's camera
// (emitter.viewCameras, set by updateViewVariants), group 0's in renderRows, and so does each GPU ribbon split per camera
// (topology.viewCameras, updateTopologyViewVariants). Without a camera the rows stay as they were.
auto updateRenderView(Emitter& emitter, SpawnableHost& host, const Node3D* root, double elapsed, String& error) -> Result
{
    emitter.renderTime = static_cast<float>(std::max(0.0, elapsed - emitter.startTime));
    auto view = std::array<float, 20>{};
    std::copy_n(emitter.renderRows.begin(), 16, view.begin()); // rows 4-7: the draw rows, not the camera's
    std::copy(emitter.renderProjection.begin(), emitter.renderProjection.end(), view.begin() + 16);
    if (const auto result = groupViews(host, emitter.viewCameras, view, emitter.viewGroupRows, error); result != Result::Ok)
        return result;
    if (!emitter.viewGroupRows.empty())
    {
        view = emitter.viewGroupRows.front();
    }
    else
    {
        auto* viewport = root ? root->get_viewport() : nullptr;
        auto* camera = render_views::cameraFor(emitter.sort.view, root, viewport ? viewport->get_camera_3d() : nullptr); // #128
        if (camera)
            if (const auto result = cameraView(host, *camera, view, error); result != Result::Ok) return result;
    }
    std::copy(view.begin(), view.begin() + 16, emitter.renderRows.begin());
    std::copy(view.begin() + 16, view.end(), emitter.renderProjection.begin());
    for (auto& topology : emitter.particleResources().topologies)
        if (const auto result = groupViews(host, topology.viewCameras, view, topology.viewGroupRows, error); result != Result::Ok)
            return result;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
