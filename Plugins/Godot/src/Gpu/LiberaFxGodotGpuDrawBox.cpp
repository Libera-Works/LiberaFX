// The box of GPU draws for an editor's preview (#413). See LiberaFxGodotGpuDrawBox.h.
#include "LiberaFxGodotGpuDrawBox.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaGpuDrawBox.h"
#include "Shaders/LiberaGpuStripBox.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto kLbWordBytes = host::kLbDrawnBoxWords * 4u;
// std430: InstanceCount, MeshCentre (at 16), MeshExtent, ToBox[3].
constexpr auto kLbInstanceConstants = 96u;
// std430: SegmentCapacity, HalfWidth, ToBox[3] (at 16).
constexpr auto kLbStripConstants = 64u;

class DrawBoxCallable final : public CallableCustom {
public:
    explicit DrawBoxCallable(const std::shared_ptr<GpuDrawBoxPass::Download>& download) : download_(download) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU draw box readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        auto words = std::array<std::uint32_t, host::kLbDrawnBoxWords>{};
        if (count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY)
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            if (bytes.size() >= static_cast<std::int64_t>(kLbWordBytes)) std::memcpy(words.data(), bytes.ptr(), kLbWordBytes);
        }
        // The Callable holds the download, so what a Spawnable instance drew last still counts when it is gone.
        std::lock_guard<std::mutex> guard(download_->lock);
        download_->pending = false;
        auto box = host::Box{};
        const auto log = download_->log.lock();
        if (!log || !host::decodeDrawnBox(words.data(), box)) return;
        std::lock_guard<std::mutex> logGuard(log->lock);
        log->seen[download_->key].add(box, download_->camera);
    }

private:
    std::shared_ptr<GpuDrawBoxPass::Download> download_;
};

void putRows(std::uint8_t* data, const std::array<double, 12>& rows)
{
    for (auto index = 0u; index < 12u; ++index) putFloat(data + index * 4, static_cast<float>(rows[index]));
}

// True when this draw can be measured now: its words are 0 and its uniform set (Box after inputs) is ready.
auto begin(RenderingDevice& device, const RID& shader, GpuDrawBoxPass& pass, const std::vector<RID>& inputs, bool& failed) -> bool
{
    if (!pass.download) pass.download = std::make_shared<GpuDrawBoxPass::Download>();
    {
        std::lock_guard<std::mutex> guard(pass.download->lock);
        if (pass.download->pending) return false;
    }
    auto zero = PackedByteArray{};
    zero.resize(kLbWordBytes);
    zero.fill(0);
    failed = true;
    if (!pass.words.is_valid()) pass.words = device.storage_buffer_create(kLbWordBytes, zero);
    if (!pass.words.is_valid()) return false;
    if (pass.measured != inputs.front() || !pass.uniforms.is_valid() || !device.uniform_set_is_valid(pass.uniforms))
    {
        if (pass.uniforms.is_valid() && device.uniform_set_is_valid(pass.uniforms)) device.free_rid(pass.uniforms);
        auto bindings = TypedArray<RDUniform>{};
        for (auto index = std::size_t{}; index < inputs.size(); ++index)
            bindings.append(gpu_runtime_detail::storageUniform(static_cast<std::int32_t>(index), inputs[index]));
        bindings.append(gpu_runtime_detail::storageUniform(static_cast<std::int32_t>(inputs.size()), pass.words));
        pass.uniforms = device.uniform_set_create(bindings, shader, 0);
        pass.measured = inputs.front();
        if (!pass.uniforms.is_valid()) return false;
    }
    if (device.buffer_update(pass.words, 0, kLbWordBytes, zero) != OK) return false;
    failed = false;
    return true;
}

// After the compute list: the words come back a frame or two later.
auto download(RenderingDevice& device, const GpuDrawBoxes& boxes, GpuDrawBoxPass& pass, const GpuDrawBoxPlace& place) -> bool
{
    auto& state = *pass.download;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        state.pending = true;
        state.key = place.key;
        state.camera = place.camera;
        state.log = boxes.log;
    }
    if (device.buffer_get_data_async(pass.words, Callable(memnew(DrawBoxCallable(pass.download))), 0, kLbWordBytes) == OK) return true;
    std::lock_guard<std::mutex> guard(state.lock);
    state.pending = false;
    return false;
}

auto pipelineReady(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> bool
{
    return pipeline.is_valid() || liberafx::godot_adapter::sharedCompute(device, source, name, shader, pipeline, error);
}

// Where a draw whose places are relative to the emitter's sort anchor is, seen from its Bounds. An absent box is Fixed at the owner.
auto placeOf(const Emitter& emitter, const bounds::Box& box, const bounds::Owner& owner, std::string renderer) -> GpuDrawBoxPlace
{
    auto place = GpuDrawBoxPlace{};
    const auto camera = bounds::cameraOf(box, owner);
    const auto eye = std::array<double, 3>{camera.x, camera.y, camera.z};
    const auto mode = box.camera ? draw::BoundsMode::Camera : draw::BoundsMode::Fixed;
    const auto frame = bounds::hostMatrix(owner.transform);
    auto fromWorld = std::array<double, 12>{};
    place.valid = host::drawnBoxRows(mode, owner.coordinates, frame, eye, {}, fromWorld) &&
        host::drawnBoxRows(mode, owner.coordinates, frame, eye, {emitter.sortAnchor.x, emitter.sortAnchor.y, emitter.sortAnchor.z}, place.toBox);
    place.camera = host::applyRows(fromWorld, eye);
    place.key = {emitter.nodeId, std::move(renderer), box.camera};
    return place;
}

} // namespace

void placeDrawBoxes(std::vector<Emitter>& emitters, const Node3D* root, const SpawnableHost& host)
{
    const auto owner = bounds::ownerOf(root ? root->get_parent() : nullptr, host.coordinateBasis());
    for (auto& emitter : emitters)
    {
        auto scopeOwner = owner; // as placeSortedDraws places the box itself
        if (emitter.instanceId != 0) scopeOwner.transform.origin = emitter.sortAnchor;
        auto& place = emitter.drawBoxPlace;
        place = {};
        if (const auto& multiMesh = emitter.particleResources().multiMesh; multiMesh.is_valid())
        {
            place = placeOf(emitter, emitter.bounds, scopeOwner, emitter.rendererId);
            place.meshExtent = {0.5, 0.5, 0.0}; // a sprite's quad
            if (emitter.model)
            {
                const auto mesh = multiMesh->get_mesh();
                place.valid = place.valid && mesh.is_valid();
                const auto box = emitter.movingBox ? *emitter.movingBox : mesh.is_valid() ? mesh->get_aabb() : AABB{};
                const auto centre = box.get_center(), half = box.size * 0.5;
                place.meshCentre = {centre.x, centre.y, centre.z};
                place.meshExtent = {half.x, half.y, half.z};
            }
        }
        // A ribbon's points are in effect space.
        const auto effect = anchoredRows(emitter);
        emitter.stripBoxPlaces.clear();
        for (const auto& strip : emitter.topologyDraws)
        {
            auto at = placeOf(emitter, strip.bounds, scopeOwner, sprites::idText(strip.nodeId));
            const auto toBox = at.toBox;
            for (auto row = std::size_t{}; row < 3; ++row)
                for (auto column = std::size_t{}; column < 4; ++column)
                    at.toBox[row * 4 + column] = toBox[row * 4] * double{effect[column]} + toBox[row * 4 + 1] * double{effect[4 + column]} +
                        toBox[row * 4 + 2] * double{effect[8 + column]} + (column == 3 ? toBox[row * 4 + 3] : 0.0);
            const auto scale = std::sqrt(at.toBox[0] * at.toBox[0] + at.toBox[4] * at.toBox[4] + at.toBox[8] * at.toBox[8]);
            at.meshExtent = {0.5 * std::abs(double{strip.sizeScale}) * scale, 0, 0};
            at.valid = at.valid && !strip.publishOnly;
            emitter.stripBoxPlaces.push_back(std::move(at));
        }
    }
}

auto recordDrawBox(RenderingDevice& device, GpuDrawBoxes& boxes, Emitter& emitter, String& error) -> bool
{
    auto& resources = emitter.particleResources();
    const auto& place = emitter.drawBoxPlace;
    auto* server = RenderingServer::get_singleton();
    if (!place.valid || emitter.metaball || emitter.decal || resources.multiMesh.is_null() || !server) return true;
    const auto instances = emitter.capacity * (emitter.model ? 1u : std::max(1u, gpu_runtime_detail::spriteParts(emitter)));
    const auto buffer = server->multimesh_get_buffer_rd_rid(resources.multiMesh->get_rid());
    if (instances == 0 || !buffer.is_valid()) return true;
    if (!pipelineReady(device, liberafx::gpu::shaders::kLbGpuDrawBox, "LiberaFX GPU draw box", boxes.instanceShader, boxes.instancePipeline, error))
        return false;
    if (resources.drawBoxes.empty()) resources.drawBoxes.resize(1);
    auto& pass = resources.drawBoxes.front();
    auto failed = false;
    if (!begin(device, boxes.instanceShader, pass, {buffer}, failed)) return !failed;
    auto push = PackedByteArray{};
    push.resize(kLbInstanceConstants);
    push.fill(0);
    auto* data = push.ptrw();
    putWord(data, instances);
    for (auto axis = 0u; axis < 3u; ++axis)
    {
        putFloat(data + 16 + axis * 4, static_cast<float>(place.meshCentre[axis]));
        putFloat(data + 32 + axis * 4, static_cast<float>(place.meshExtent[axis]));
    }
    putRows(data + 48, place.toBox);
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    device.compute_list_bind_compute_pipeline(list, boxes.instancePipeline);
    device.compute_list_bind_uniform_set(list, pass.uniforms, 0);
    device.compute_list_set_push_constant(list, push, kLbInstanceConstants);
    // The instances of this frame only: the rows past the live ones are old.
    dispatchInstances(device, list, resources.live, kLbLiveInstanceGroups, (instances + 63) / 64);
    device.compute_list_end();
    return download(device, boxes, pass, place);
}

auto recordStripBoxes(RenderingDevice& device, GpuDrawBoxes& boxes, Emitter& emitter, String& error) -> bool
{
    auto& resources = emitter.particleResources();
    for (auto index = std::size_t{}; index < emitter.topologyDraws.size() && index < resources.topologies.size() &&
        index < emitter.stripBoxPlaces.size(); ++index)
    {
        const auto& topology = resources.topologies[index];
        const auto& place = emitter.stripBoxPlaces[index];
        if (!place.valid || topology.reset || topology.drawSkipped) continue; // reset: no step has built it yet
        if (!pipelineReady(device, liberafx::gpu::shaders::kLbGpuStripBox, "LiberaFX GPU strip box", boxes.stripShader, boxes.stripPipeline, error))
            return false;
        if (resources.drawBoxes.size() < index + 2) resources.drawBoxes.resize(index + 2); // 0: the particles
        auto& pass = resources.drawBoxes[index + 1];
        auto failed = false;
        if (!begin(device, boxes.stripShader, pass, {topology.points, topology.segments, topology.counters}, failed))
        {
            if (failed) return false;
            continue;
        }
        auto push = PackedByteArray{};
        push.resize(kLbStripConstants);
        push.fill(0);
        auto* data = push.ptrw();
        putWord(data, topology.pointCapacity);
        putFloat(data + 4, static_cast<float>(place.meshExtent[0]));
        putRows(data + 16, place.toBox);
        const auto list = device.compute_list_begin();
        if (list < 0) return false;
        device.compute_list_bind_compute_pipeline(list, boxes.stripPipeline);
        device.compute_list_bind_uniform_set(list, pass.uniforms, 0);
        device.compute_list_set_push_constant(list, push, kLbStripConstants);
        device.compute_list_dispatch(list, (topology.pointCapacity + 63u) / 64u, 1, 1);
        device.compute_list_end();
        if (!download(device, boxes, pass, place)) return false;
    }
    return true;
}

void releaseDrawBoxes(RenderingDevice& device, std::vector<GpuDrawBoxPass>& passes)
{
    for (auto& pass : passes)
    {
        if (pass.uniforms.is_valid() && device.uniform_set_is_valid(pass.uniforms)) device.free_rid(pass.uniforms);
        if (pass.words.is_valid()) device.free_rid(pass.words);
    }
    passes.clear();
}

} // namespace liberafx::godot_adapter::gpu_detail
