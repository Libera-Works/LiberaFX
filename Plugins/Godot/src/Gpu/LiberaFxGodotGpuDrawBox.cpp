// The box of GPU draws for an editor's preview (#413). See LiberaFxGodotGpuDrawBox.h.
#include "LiberaFxGodotGpuDrawBox.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotProceduralMesh.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto kLbWordBytes = host::kLbDrawnBoxWords * 4u;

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

template <std::size_t Count>
void putNumbers(const std::array<double, Count>& from, float* to)
{
    for (const auto value : from) *to++ = static_cast<float>(value);
}

// True when no download of this draw is on its way.
auto isFree(GpuDrawBoxPass& pass) -> bool
{
    if (!pass.download) pass.download = std::make_shared<GpuDrawBoxPass::Download>();
    std::lock_guard<std::mutex> guard(pass.download->lock);
    return !pass.download->pending;
}

// After the compute list: the words come back a frame or two later.
auto download(RenderingDevice& device, const GpuDrawBoxes& boxes, GpuDrawBoxPass& pass, const RID& words, const GpuDrawBoxPlace& place) -> bool
{
    auto& state = *pass.download;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        state.pending = true;
        state.key = place.key;
        state.camera = place.camera;
        state.log = boxes.log;
    }
    if (device.buffer_get_data_async(words, Callable(memnew(DrawBoxCallable(pass.download))), 0, kLbWordBytes) == OK) return true;
    std::lock_guard<std::mutex> guard(state.lock);
    state.pending = false;
    return false;
}

auto ready(RenderingDevice& device, GpuWorkPrograms& programs, gpu_work::Module module, String& error) -> bool
{
    return programs.ready() || programs.create(device, module, error) == Result::Ok;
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
                const auto box = emitter.movingBox ? *emitter.movingBox : !mesh.is_valid() ? AABB{}
                    : emitter.proceduralModel.empty() ? mesh->get_aabb() : ProceduralMesh::boxOf(mesh);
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
    if (!place.valid || emitter.metaball || emitter.withoutNode() || resources.multiMesh.is_null() || !server) return true;
    const auto instances = emitter.capacity * (emitter.model ? 1u : std::max(1u, gpu_runtime_detail::spriteParts(emitter)));
    const auto buffer = server->multimesh_get_buffer_rd_rid(resources.multiMesh->get_rid());
    if (instances == 0 || !buffer.is_valid()) return true;
    if (!ready(device, boxes.instances, gpu_work::Module::DrawBox, error)) return false;
    if (resources.drawBoxes.empty()) resources.drawBoxes.resize(1);
    auto& pass = resources.drawBoxes.front();
    if (!isFree(pass)) return true;
    auto input = gpu_work::DrawBoxInput{};
    input.instances = instances;
    putNumbers(place.meshCentre, input.meshCentre);
    putNumbers(place.meshExtent, input.meshExtent);
    putNumbers(place.toBox, input.toBox[0]);
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    // The instances of this frame only: the rows past the live ones are old.
    auto live = gpu_work::IndirectGroups{};
    if (resources.live.enabled) live = {1, kLbLiveInstanceGroups};
    const auto box = gpu_work::addDrawBox(builder, input, 0, live);
    const RID given[]{buffer, resources.live.counts};
    auto words = RID{};
    return recordGpuWork(device, boxes.instances, builder.view(), given, 2, pass.work, box, words) && download(device, boxes, pass, words, place);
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
        if (!ready(device, boxes.strips, gpu_work::Module::StripBox, error)) return false;
        if (resources.drawBoxes.size() < index + 2) resources.drawBoxes.resize(index + 2); // 0: the particles
        auto& pass = resources.drawBoxes[index + 1];
        if (topology.pointCapacity == 0 || !isFree(pass)) continue;
        auto input = gpu_work::StripBoxInput{};
        input.segments = topology.pointCapacity;
        input.halfWidth = static_cast<float>(place.meshExtent[0]);
        putNumbers(place.toBox, input.toBox[0]);
        static thread_local auto builder = gpu_work::Builder{};
        builder.reset();
        const auto box = gpu_work::addStripBox(builder, input, {0, 1, 2});
        const RID given[]{topology.points, topology.segments, topology.counters};
        auto words = RID{};
        if (!recordGpuWork(device, boxes.strips, builder.view(), given, 3, pass.work, box, words) || !download(device, boxes, pass, words, place))
            return false;
    }
    return true;
}

void releaseDrawBoxes(RenderingDevice& device, std::vector<GpuDrawBoxPass>& passes)
{
    for (auto& pass : passes) pass.work.release(device);
    passes.clear();
}

} // namespace liberafx::godot_adapter::gpu_detail
